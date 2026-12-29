#pragma once

#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <vector>

#ifdef __ANDROID__
#include <pthread.h>
#endif

namespace falcon {

// A few worker threads that run submitted jobs in the order they were submitted. Used to do the
// start-up loading beside the main thread without starving it: with more threads than free cores
// the main thread, which is busy starting the graphics driver, would slow down.
//
//     TaskPool pool(4);
//     auto language = pool.submit([&] { return Language::load(resources, "en_us"); });
//     ...                                  // main thread keeps going
//     Language l = language.get();         // waits only if the job is not finished yet
//
// Destroying the pool finishes every queued job first. Exceptions thrown by a job come out of get().
class TaskPool {
public:
    explicit TaskPool(unsigned threads) {
        const unsigned count = std::max(1u, threads);
#ifdef __ANDROID__
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 4u * 1024u * 1024u);
        for (unsigned i = 0; i < count; ++i) {
            pthread_t tid{};
            if (pthread_create(&tid, &attr, &TaskPool::pthreadEntry, this) == 0) {
                pthreads_.push_back(tid);
            } else {
                workers_.emplace_back([this] { run(); });
            }
        }
        pthread_attr_destroy(&attr);
#else
        for (unsigned i = 0; i < count; ++i) workers_.emplace_back([this] { run(); });
#endif
    }
    ~TaskPool() {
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
    TaskPool(const TaskPool&) = delete;
    TaskPool& operator=(const TaskPool&) = delete;

    template <class F>
    [[nodiscard]] auto submit(F&& job) -> std::future<std::invoke_result_t<F>> {
        using Result = std::invoke_result_t<F>;
        auto task = std::make_shared<std::packaged_task<Result()>>(std::forward<F>(job));
        std::future<Result> future = task->get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push([task] { (*task)(); });
        }
        wake_.notify_one();
        return future;
    }

private:
    void run() {
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
                if (queue_.empty()) return;  // stopping, and nothing left to do
                job = std::move(queue_.front());
                queue_.pop();
            }
            job();
        }
    }

#ifdef __ANDROID__
    static void* pthreadEntry(void* raw) {
        pthread_setname_np(pthread_self(), "FalconTask");
        static_cast<TaskPool*>(raw)->run();
        return nullptr;
    }
    std::vector<pthread_t> pthreads_;
#endif

    std::mutex mutex_;
    std::condition_variable wake_;
    std::queue<std::function<void()>> queue_;
    std::vector<std::thread> workers_;
    bool stopping_ = false;
};

}  // namespace falcon
