#pragma once

#include "falcon/platform/sampling_profiler.hpp"
#include "falcon/platform/system_info.hpp"
#include "falcon/util/log.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

#ifdef __ANDROID__
#include <pthread.h>
#endif

namespace falcon {

// A few worker threads that always run the waiting job with the smallest priority number first (for world
// streaming: priority is the distance to the player, so the nearest chunks are made first). Jobs report their
// results themselves (typically into a mutex-protected list the main thread drains); the pool has no futures.
// Destroying the pool finishes the jobs that are running and drops the ones still waiting.
//
// All the threads it will ever use are made at the start, but only the first `active` of them take jobs (setActive changes that): the rest sleep. So the world can be made by
// most of the PC while it loads, and by about half of it once it is being played. The threads run at below-normal priority, so the frame thread keeps its core either way.
class PriorityPool {
public:
    explicit PriorityPool(unsigned threads) : active_(std::max(1u, threads)) {
        const unsigned count = std::max(1u, threads);
#ifdef __ANDROID__
        // Android Bionic std::thread defaults to a 1 MB stack, which overflows during Overworld
        // chunk generation, cave/ore/structure decoration, and deep JSON density evaluation.
        // Spawn worker threads with a 4 MB stack via pthread_attr_setstacksize.
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 6u * 1024u * 1024u);
        for (unsigned i = 0; i < count; ++i) {
            auto* arg = new WorkerArg{this, i};
            pthread_t tid{};
            if (pthread_create(&tid, &attr, &PriorityPool::pthreadEntry, arg) == 0) {
                pthreads_.push_back(tid);
            } else {
                delete arg;
                workers_.emplace_back([this, i] { run(i); });
            }
        }
        pthread_attr_destroy(&attr);
#else
        for (unsigned i = 0; i < count; ++i) workers_.emplace_back([this, i] { run(i); });
#endif
    }
    ~PriorityPool() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
#ifdef __ANDROID__
        for (pthread_t tid : pthreads_) pthread_join(tid, nullptr);
#endif
        for (std::thread& worker : workers_) worker.join();
    }
    PriorityPool(const PriorityPool&) = delete;
    PriorityPool& operator=(const PriorityPool&) = delete;

    void submit(float priority, std::function<void()> job) { push(Task{priority, 0, std::move(job), 0, 0, 0.0f, false}); }
    // A job about a place (chunk x, z) seen from (fromX, fromZ): priority = squared distance + bias, worked out again by reprioritize().
    void submitAt(int x, int z, int fromX, int fromZ, float bias, std::function<void()> job) {
        push(Task{distance(x, z, fromX, fromZ) + bias, 0, std::move(job), x, z, bias, true});
    }
    // The player moved: the jobs that wait at a place are sorted by where the player is now, not by where the player was when they were asked for.
    void reprioritize(int fromX, int fromZ) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<Task> tasks;
        tasks.reserve(queue_.size());
        while (!queue_.empty()) {
            tasks.push_back(std::move(const_cast<Task&>(queue_.top())));
            queue_.pop();
        }
        for (Task& task : tasks) {
            if (task.placed) task.priority = distance(task.x, task.z, fromX, fromZ) + task.bias;
        }
        queue_ = std::priority_queue<Task>(std::less<Task>(), std::move(tasks));
    }
    // Drops every job that has not started yet.
    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_ = {};
    }
    // Blocks until no job is waiting and none is running (after clear(): what was started has finished).
    void waitIdle() {
        std::unique_lock<std::mutex> lock(mutex_);
        idle_.wait(lock, [this] { return queue_.empty() && running_ == 0; });
    }
    [[nodiscard]] std::size_t waiting() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }
    [[nodiscard]] unsigned threadCount() const {
#ifdef __ANDROID__
        return static_cast<unsigned>(pthreads_.size() + workers_.size());
#else
        return static_cast<unsigned>(workers_.size());
#endif
    }
    // How many of the threads take jobs (1 .. threadCount()). A thread that is in the middle of a job finishes it first.
    void setActive(unsigned active) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            active_ = std::clamp(active, 1u, threadCount());
        }
        wake_.notify_all();
    }
    [[nodiscard]] unsigned activeCount() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return active_;
    }

private:
    struct Task {
        float priority;
        std::uint64_t order;  // first come, first served among equals
        std::function<void()> job;
        int x, z;  // the place, when `placed`
        float bias;
        bool placed;
        bool operator<(const Task& other) const {  // std::priority_queue keeps the greatest first, so invert
            return priority != other.priority ? priority > other.priority : order > other.order;
        }
    };

    static float distance(int x, int z, int fromX, int fromZ) {
        const float dx = static_cast<float>(x - fromX), dz = static_cast<float>(z - fromZ);
        return dx * dx + dz * dz;
    }
    void push(Task task) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            task.order = next_++;
            queue_.push(std::move(task));
        }
        wake_.notify_one();
    }

    void run(unsigned index) {
        falcon::profiler::registerThread("worker");  // (does nothing unless FALCON_SAMPLE is set)
        lowerCurrentThreadPriority();
        for (;;) {
            Task task;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this, index] { return stopping_ || (index < active_ && !queue_.empty()); });
                if (stopping_) return;
                task = std::move(const_cast<Task&>(queue_.top()));
                queue_.pop();
                ++running_;
            }
            try {
                task.job();
            } catch (const std::exception& e) {
                falcon::log::writef(falcon::log::Level::Error, "worker", "worker job exception: %s", e.what());
            } catch (...) {
                falcon::log::write(falcon::log::Level::Error, "worker", "worker job threw unknown exception");
            }
            {
                std::lock_guard<std::mutex> lock(mutex_);
                --running_;
            }
            idle_.notify_all();
        }
    }

#ifdef __ANDROID__
    struct WorkerArg {
        PriorityPool* self;
        unsigned index;
    };
    static void* pthreadEntry(void* raw) {
        pthread_setname_np(pthread_self(), "FalconWorker");
        auto* arg = static_cast<WorkerArg*>(raw);
        PriorityPool* self = arg->self;
        const unsigned index = arg->index;
        delete arg;
        self->run(index);
        return nullptr;
    }
    std::vector<pthread_t> pthreads_;
#endif

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    unsigned running_ = 0;  // jobs being run (under mutex_)
    std::priority_queue<Task> queue_;
    std::vector<std::thread> workers_;
    std::uint64_t next_ = 0;
    unsigned active_ = 1;  // (under mutex_)
    bool stopping_ = false;
};

}  // namespace falcon
