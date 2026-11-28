#ifndef PS3_BS_THREAD_POOL_HPP
#define PS3_BS_THREAD_POOL_HPP

#include "ps3_threads_shim.h"
#include <vector>
#include <functional>
#include <type_traits>
#include <utility>
#include <cstdint>

namespace BS {

using concurrency_t = unsigned int;
using priority_t = int8_t;

namespace pr {
constexpr priority_t highest = 127;
constexpr priority_t high = 64;
constexpr priority_t normal = 0;
constexpr priority_t low = -64;
constexpr priority_t lowest = -128;
}

template <typename T>
class multi_future : public std::vector<std::future<T>> {
  public:
    using std::vector<std::future<T>>::vector;
    void wait() const {
        for (const auto& f : *this) {
            f.wait();
        }
    }
};

class thread_pool {
  public:
    thread_pool() : mThreadCount(1) {}
    explicit thread_pool(concurrency_t numThreads) : mThreadCount(numThreads ? numThreads : 1) {}
    explicit thread_pool(const std::function<void()>& initTask) : mThreadCount(1) {
        if (initTask) {
            initTask();
        }
    }
    thread_pool(concurrency_t numThreads, const std::function<void()>& initTask)
        : mThreadCount(numThreads ? numThreads : 1) {
        if (initTask) {
            initTask();
        }
    }
    ~thread_pool() = default;

    void pause() {}
    void unpause() {}
    void wait() {}
    bool is_paused() const { return false; }
    concurrency_t get_thread_count() const { return mThreadCount; }

    template <typename F, typename R = std::invoke_result_t<std::decay_t<F>>>
    std::future<R> submit_task(F&& task, priority_t = 0) {
        std::promise<R> p;
        if constexpr (std::is_void_v<R>) {
            std::forward<F>(task)();
            p.set_value();
        } else {
            p.set_value(std::forward<F>(task)());
        }
        return p.get_future();
    }

  private:
    concurrency_t mThreadCount = 1;
};

}

#endif
