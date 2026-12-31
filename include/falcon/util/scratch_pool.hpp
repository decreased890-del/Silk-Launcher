#pragma once

#include <memory>
#include <mutex>
#include <vector>

namespace falcon {

// Big working buffers shared by the worker threads, in place of one per thread: a job takes one and hands it back when it
// ends, so as many exist as jobs ever ran at the same moment (one or two for lighting), not one for every worker.
template <class T>
class ScratchPool {
public:
    struct Return {
        ScratchPool* pool = nullptr;
        void operator()(T* item) const {
            const std::lock_guard<std::mutex> lock(pool->mutex_);
            pool->free_.emplace_back(item);
        }
    };
    using Lease = std::unique_ptr<T, Return>;

    [[nodiscard]] Lease take() {
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (!free_.empty()) {
                Lease lease(free_.back().release(), Return{this});
                free_.pop_back();
                return lease;
            }
        }
        return Lease(new T(), Return{this});
    }

private:
    std::mutex mutex_;
    std::vector<std::unique_ptr<T>> free_;
};

}  // namespace falcon
