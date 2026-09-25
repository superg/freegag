#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>



namespace freegag
{

inline constexpr uint32_t runtime_infinite_wait = UINT32_MAX;

class RuntimeManualResetEvent;

class RuntimeMutex
{
public:
    RuntimeMutex()
        : mutex_(std::make_unique<std::recursive_mutex>())
    {
    }


    RuntimeMutex(RuntimeMutex &&) noexcept = default;
    RuntimeMutex &operator=(RuntimeMutex &&) noexcept = default;
    RuntimeMutex(const RuntimeMutex &) = delete;
    RuntimeMutex &operator=(const RuntimeMutex &) = delete;
    void lock()
    {
        mutex_->lock();
    }


    void unlock()
    {
        mutex_->unlock();
    }

private:
    std::unique_ptr<std::recursive_mutex> mutex_;
};
using RuntimeThreadId = std::thread::id;

inline RuntimeThreadId runtime_thread_id()
{
    return std::this_thread::get_id();
}


inline void runtime_sleep(uint32_t milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}


inline void lock_runtime_mutex(RuntimeMutex *mutex)
{
    mutex->lock();
}


inline void lock_runtime_mutex_forever(RuntimeMutex *mutex, uint32_t)
{
    mutex->lock();
}


inline void unlock_runtime_mutex(RuntimeMutex *mutex)
{
    mutex->unlock();
}


inline void wait_runtime_event(RuntimeManualResetEvent *event);

class RuntimeManualResetEvent
{
public:
    explicit RuntimeManualResetEvent(bool signaled = false)
        : signaled_(signaled)
    {
    }


    void set()
    {
        {
            std::lock_guard lock(mutex_);
            signaled_ = true;
        }
        changed_.notify_all();
    }


    void reset()
    {
        std::lock_guard lock(mutex_);
        signaled_ = false;
    }


    void wait()
    {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return signaled_; });
    }


    bool wait_for(std::chrono::milliseconds timeout)
    {
        std::unique_lock lock(mutex_);

        return changed_.wait_for(lock, timeout, [&] { return signaled_; });
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool signaled_{};
};

inline void wait_runtime_event(RuntimeManualResetEvent *event)
{
    event->wait();
}


inline void set_runtime_event(RuntimeManualResetEvent *event)
{
    event->set();
}

template<typename T, typename... Arguments>
T *add_owned_object(std::vector<std::unique_ptr<T>> &objects, Arguments &&...arguments)
{
    auto object = std::make_unique<T>(std::forward<Arguments>(arguments)...);
    T *result = object.get();
    objects.push_back(std::move(object));

    return result;
}


template<typename T>
bool remove_owned_object(std::vector<std::unique_ptr<T>> &objects, const T *object)
{
    return std::erase_if(objects, [object](const std::unique_ptr<T> &candidate) { return candidate.get() == object; }) != 0;
}

}
