#ifndef PS3_THREADS_SHIM_H
#define PS3_THREADS_SHIM_H

#ifdef __cplusplus

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <future>
#include <chrono>
#include <memory>
#include <functional>
#include <optional>
#include <type_traits>
#include <utility>
#include <unistd.h>

#ifndef _GLIBCXX_HAS_GTHREADS
namespace std {

using ::snprintf;
using ::vsnprintf;
using ::strtof;
using ::strtold;
using ::strtoll;
using ::strtoull;

#ifndef _GLIBCXX_USE_C99_MATH_TR1
using ::round;
using ::roundf;
inline float round(float x) { return ::roundf(x); }
inline long double round(long double x) { return (long double)::round((double)x); }
using ::lround;
using ::lroundf;
inline long lround(float x) { return ::lroundf(x); }
using ::llround;
using ::llroundf;
inline long long llround(float x) { return ::llroundf(x); }
using ::trunc;
using ::truncf;
inline float trunc(float x) { return ::truncf(x); }
using ::log2;
using ::log2f;
inline float log2(float x) { return ::log2f(x); }
using ::exp2;
using ::exp2f;
inline float exp2(float x) { return ::exp2f(x); }
using ::cbrt;
using ::cbrtf;
inline float cbrt(float x) { return ::cbrtf(x); }
using ::copysign;
using ::copysignf;
inline float copysign(float x, float y) { return ::copysignf(x, y); }
using ::hypot;
using ::hypotf;
inline float hypot(float x, float y) { return ::hypotf(x, y); }
using ::fmax;
using ::fmaxf;
inline float fmax(float x, float y) { return ::fmaxf(x, y); }
using ::fmin;
using ::fminf;
inline float fmin(float x, float y) { return ::fminf(x, y); }
using ::fdim;
using ::fdimf;
inline float fdim(float x, float y) { return ::fdimf(x, y); }
using ::fma;
using ::fmaf;
inline float fma(float x, float y, float z) { return ::fmaf(x, y, z); }
using ::remainder;
using ::remainderf;
inline float remainder(float x, float y) { return ::remainderf(x, y); }
using ::rint;
using ::rintf;
inline float rint(float x) { return ::rintf(x); }
using ::lrint;
using ::lrintf;
inline long lrint(float x) { return ::lrintf(x); }
using ::llrint;
using ::llrintf;
inline long long llrint(float x) { return ::llrintf(x); }
using ::nearbyint;
using ::nearbyintf;
inline float nearbyint(float x) { return ::nearbyintf(x); }
using ::expm1;
using ::expm1f;
inline float expm1(float x) { return ::expm1f(x); }
using ::log1p;
using ::log1pf;
inline float log1p(float x) { return ::log1pf(x); }
using ::acosh;
using ::acoshf;
inline float acosh(float x) { return ::acoshf(x); }
using ::asinh;
using ::asinhf;
inline float asinh(float x) { return ::asinhf(x); }
using ::atanh;
using ::atanhf;
inline float atanh(float x) { return ::atanhf(x); }
using ::erf;
using ::erff;
inline float erf(float x) { return ::erff(x); }
using ::erfc;
using ::erfcf;
inline float erfc(float x) { return ::erfcf(x); }
using ::tgamma;
using ::tgammaf;
inline float tgamma(float x) { return ::tgammaf(x); }
using ::lgamma;
using ::lgammaf;
inline float lgamma(float x) { return ::lgammaf(x); }
using ::nextafter;
using ::nextafterf;
inline float nextafter(float x, float y) { return ::nextafterf(x, y); }
using ::logb;
using ::logbf;
inline float logb(float x) { return ::logbf(x); }
using ::ilogb;
using ::ilogbf;
inline int ilogb(float x) { return ::ilogbf(x); }
using ::scalbn;
using ::scalbnf;
inline float scalbn(float x, int n) { return ::scalbnf(x, n); }
using ::scalbln;
using ::scalblnf;
inline float scalbln(float x, long n) { return ::scalblnf(x, n); }
using ::nan;
using ::nanf;
#endif

#if !_GLIBCXX_USE_C99_STDLIB
inline int stoi(const string& str, size_t* idx = nullptr, int base = 10) {
    char* endp = nullptr;
    long v = ::strtol(str.c_str(), &endp, base);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return (int)v;
}

inline long stol(const string& str, size_t* idx = nullptr, int base = 10) {
    char* endp = nullptr;
    long v = ::strtol(str.c_str(), &endp, base);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline unsigned long stoul(const string& str, size_t* idx = nullptr, int base = 10) {
    char* endp = nullptr;
    unsigned long v = ::strtoul(str.c_str(), &endp, base);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline long long stoll(const string& str, size_t* idx = nullptr, int base = 10) {
    char* endp = nullptr;
    long long v = ::strtoll(str.c_str(), &endp, base);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline unsigned long long stoull(const string& str, size_t* idx = nullptr, int base = 10) {
    char* endp = nullptr;
    unsigned long long v = ::strtoull(str.c_str(), &endp, base);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline float stof(const string& str, size_t* idx = nullptr) {
    char* endp = nullptr;
    float v = ::strtof(str.c_str(), &endp);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline double stod(const string& str, size_t* idx = nullptr) {
    char* endp = nullptr;
    double v = ::strtod(str.c_str(), &endp);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}

inline long double stold(const string& str, size_t* idx = nullptr) {
    char* endp = nullptr;
    long double v = ::strtold(str.c_str(), &endp);
    if (idx) *idx = (size_t)(endp - str.c_str());
    return v;
}
#endif

#if !_GLIBCXX_USE_C99_STDIO
inline string to_string(float val) {
    char buf[64];
    ::snprintf(buf, sizeof(buf), "%f", (double)val);
    return string(buf);
}

inline string to_string(double val) {
    char buf[64];
    ::snprintf(buf, sizeof(buf), "%f", val);
    return string(buf);
}

inline string to_string(long double val) {
    char buf[128];
    ::snprintf(buf, sizeof(buf), "%Lf", val);
    return string(buf);
}
#endif

class mutex {
  public:
    constexpr mutex() noexcept = default;
    ~mutex() = default;
    mutex(const mutex&) = delete;
    mutex& operator=(const mutex&) = delete;
    void lock() noexcept {}
    bool try_lock() noexcept { return true; }
    void unlock() noexcept {}
};

class recursive_mutex {
  public:
    constexpr recursive_mutex() noexcept = default;
    ~recursive_mutex() = default;
    recursive_mutex(const recursive_mutex&) = delete;
    recursive_mutex& operator=(const recursive_mutex&) = delete;
    void lock() noexcept {}
    bool try_lock() noexcept { return true; }
    void unlock() noexcept {}
};

enum class cv_status { no_timeout, timeout };

class condition_variable {
  public:
    condition_variable() = default;
    ~condition_variable() = default;
    condition_variable(const condition_variable&) = delete;
    condition_variable& operator=(const condition_variable&) = delete;
    void notify_one() noexcept {}
    void notify_all() noexcept {}
    void wait(unique_lock<mutex>&) noexcept {}
    template <class Predicate>
    void wait(unique_lock<mutex>& lock, Predicate pred) {
        while (!pred()) {
            wait(lock);
        }
    }
    template <class Rep, class Period>
    cv_status wait_for(unique_lock<mutex>&, const chrono::duration<Rep, Period>&) {
        return cv_status::no_timeout;
    }
    template <class Rep, class Period, class Predicate>
    bool wait_for(unique_lock<mutex>&, const chrono::duration<Rep, Period>&, Predicate pred) {
        return pred();
    }
    template <class Clock, class Duration>
    cv_status wait_until(unique_lock<mutex>&, const chrono::time_point<Clock, Duration>&) {
        return cv_status::no_timeout;
    }
    template <class Clock, class Duration, class Predicate>
    bool wait_until(unique_lock<mutex>&, const chrono::time_point<Clock, Duration>&, Predicate pred) {
        return pred();
    }
};

template <typename T>
struct __ps3_future_state {
    optional<T> value;
    bool ready = false;
};

template <>
struct __ps3_future_state<void> {
    bool ready = false;
};

template <typename T>
class shared_future;

template <typename T>
class future {
  public:
    future() noexcept = default;
    explicit future(shared_ptr<__ps3_future_state<T>> state) noexcept : mState(std::move(state)) {}
    future(future&&) noexcept = default;
    future& operator=(future&&) noexcept = default;
    future(const future&) = delete;
    future& operator=(const future&) = delete;

    bool valid() const noexcept { return mState != nullptr; }
    void wait() const noexcept {}

    template <class Rep, class Period>
    future_status wait_for(const chrono::duration<Rep, Period>&) const {
        return future_status::ready;
    }
    template <class Clock, class Duration>
    future_status wait_until(const chrono::time_point<Clock, Duration>&) const {
        return future_status::ready;
    }

    T get() {
        auto st = std::move(mState);
        if (st && st->value.has_value()) {
            return std::move(*st->value);
        }
        return T{};
    }

    shared_future<T> share() noexcept;

    shared_ptr<__ps3_future_state<T>> mState;
};

template <>
class future<void> {
  public:
    future() noexcept = default;
    explicit future(shared_ptr<__ps3_future_state<void>> state) noexcept : mState(std::move(state)) {}
    future(future&&) noexcept = default;
    future& operator=(future&&) noexcept = default;
    future(const future&) = delete;
    future& operator=(const future&) = delete;

    bool valid() const noexcept { return mState != nullptr; }
    void wait() const noexcept {}

    template <class Rep, class Period>
    future_status wait_for(const chrono::duration<Rep, Period>&) const {
        return future_status::ready;
    }
    template <class Clock, class Duration>
    future_status wait_until(const chrono::time_point<Clock, Duration>&) const {
        return future_status::ready;
    }

    void get() { mState.reset(); }

    shared_future<void> share() noexcept;

    shared_ptr<__ps3_future_state<void>> mState;
};

template <typename T>
class shared_future {
  public:
    shared_future() noexcept = default;
    shared_future(const shared_future&) noexcept = default;
    shared_future(shared_future&&) noexcept = default;
    shared_future& operator=(const shared_future&) noexcept = default;
    shared_future& operator=(shared_future&&) noexcept = default;
    shared_future(future<T>&& other) noexcept : mState(std::move(other.mState)) {}
    explicit shared_future(shared_ptr<__ps3_future_state<T>> state) noexcept : mState(std::move(state)) {}

    bool valid() const noexcept { return mState != nullptr; }
    void wait() const noexcept {}

    template <class Rep, class Period>
    future_status wait_for(const chrono::duration<Rep, Period>&) const {
        return future_status::ready;
    }
    template <class Clock, class Duration>
    future_status wait_until(const chrono::time_point<Clock, Duration>&) const {
        return future_status::ready;
    }

    const T& get() const {
        static T sDefault{};
        if (mState && mState->value.has_value()) {
            return *mState->value;
        }
        return sDefault;
    }

  private:
    shared_ptr<__ps3_future_state<T>> mState;
};

template <>
class shared_future<void> {
  public:
    shared_future() noexcept = default;
    shared_future(const shared_future&) noexcept = default;
    shared_future(shared_future&&) noexcept = default;
    shared_future& operator=(const shared_future&) noexcept = default;
    shared_future& operator=(shared_future&&) noexcept = default;
    shared_future(future<void>&& other) noexcept : mState(std::move(other.mState)) {}
    explicit shared_future(shared_ptr<__ps3_future_state<void>> state) noexcept : mState(std::move(state)) {}

    bool valid() const noexcept { return mState != nullptr; }
    void wait() const noexcept {}

    template <class Rep, class Period>
    future_status wait_for(const chrono::duration<Rep, Period>&) const {
        return future_status::ready;
    }
    template <class Clock, class Duration>
    future_status wait_until(const chrono::time_point<Clock, Duration>&) const {
        return future_status::ready;
    }

    void get() const {}

  private:
    shared_ptr<__ps3_future_state<void>> mState;
};

template <typename T>
inline shared_future<T> future<T>::share() noexcept {
    return shared_future<T>(std::move(*this));
}

inline shared_future<void> future<void>::share() noexcept {
    return shared_future<void>(std::move(*this));
}

template <typename T>
class promise {
  public:
    promise() : mState(make_shared<__ps3_future_state<T>>()) {}
    promise(promise&&) noexcept = default;
    promise& operator=(promise&&) noexcept = default;
    promise(const promise&) = delete;
    promise& operator=(const promise&) = delete;

    future<T> get_future() { return future<T>(mState); }

    void set_value(const T& val) {
        if (mState) {
            mState->value = val;
            mState->ready = true;
        }
    }
    void set_value(T&& val) {
        if (mState) {
            mState->value = std::move(val);
            mState->ready = true;
        }
    }

  private:
    shared_ptr<__ps3_future_state<T>> mState;
};

template <>
class promise<void> {
  public:
    promise() : mState(make_shared<__ps3_future_state<void>>()) {}
    promise(promise&&) noexcept = default;
    promise& operator=(promise&&) noexcept = default;
    promise(const promise&) = delete;
    promise& operator=(const promise&) = delete;

    future<void> get_future() { return future<void>(mState); }

    void set_value() {
        if (mState) {
            mState->ready = true;
        }
    }

  private:
    shared_ptr<__ps3_future_state<void>> mState;
};

}
#endif

#endif

#endif
