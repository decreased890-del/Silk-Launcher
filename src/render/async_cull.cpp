#include "falcon/render/async_cull.hpp"

#include <utility>

namespace falcon {

CullWorker::CullWorker() {
#ifdef __ANDROID__
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 2u * 1024u * 1024u);
    auto entry = +[](void* raw) -> void* {
        pthread_setname_np(pthread_self(), "FalconCull");
        static_cast<CullWorker*>(raw)->loop();
        return nullptr;
    };
    if (pthread_create(&pthread_, &attr, entry, this) == 0) {
        hasPthread_ = true;
    } else {
        thread_ = std::thread([this] { loop(); });
    }
    pthread_attr_destroy(&attr);
#else
    thread_ = std::thread([this] { loop(); });
#endif
}

CullWorker::~CullWorker() { stop(); }

void CullWorker::loop() {
    for (;;) {
        std::function<void()> work;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stopping_ || hasJob_; });
            if (stopping_) return;
            // Explicitly clear job_ (and track submission via hasJob_): under LLVM libc++'s small-object
            // optimization, std::move(std::function) clones the inline callable without nulling the source,
            // which would otherwise leave job_ != nullptr and spin work() forever while running_ == false.
            work = std::exchange(job_, nullptr);
            hasJob_ = false;
        }
        if (work) work();
        work = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            running_ = false;
        }
        cv_.notify_all();
    }
}

bool CullWorker::start(std::function<void()> job) {
    if (!job) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (running_ || stopping_) return false;
    job_ = std::move(job);
    hasJob_ = true;
    running_ = true;
    cv_.notify_one();
    return true;
}

void CullWorker::wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this] { return !running_; });
}

bool CullWorker::busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return running_;
}

void CullWorker::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) return;
        stopping_ = true;
    }
    cv_.notify_all();
#ifdef __ANDROID__
    if (hasPthread_) {
        pthread_join(pthread_, nullptr);
        hasPthread_ = false;
    }
#endif
    if (thread_.joinable()) thread_.join();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        job_ = nullptr;
        hasJob_ = false;
        running_ = false;
    }
    cv_.notify_all();
}

}  // namespace falcon
