/**
 * @file Wait.h
 * @brief A run written from top to bottom that never blocks: while it waits, the program's own event loop goes on, also one
 *        that the program has opened for a menu.
 */
#pragma once

#include <QCoreApplication>
#include <QTimer>

#include <coroutine>
#include <exception>
#include <utility>

namespace stress
{

/** Something that takes a while. Another one waits for it with co_await, or start() lets it run by itself. */
class [[nodiscard]] Task
{
public:
    struct promise_type
    {
        std::coroutine_handle<> waiting = std::noop_coroutine();

        Task get_return_object() { return Task(std::coroutine_handle<promise_type>::from_promise(*this)); }
        std::suspend_always initial_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::terminate(); }

        struct Back
        {
            bool await_ready() const noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> ended) const noexcept { return ended.promise().waiting; }
            void await_resume() const noexcept {}
        };
        Back final_suspend() noexcept { return {}; }
    };

    Task(Task&& other) noexcept : m_handle(std::exchange(other.m_handle, nullptr)) {}
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    Task& operator=(Task&&) = delete;
    ~Task() { if (m_handle) { m_handle.destroy(); } }

    void start() { m_handle.resume(); }

    bool await_ready() const noexcept { return false; }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> caller) noexcept
    {
        m_handle.promise().waiting = caller;
        return m_handle;
    }
    void await_resume() const noexcept {}

private:
    explicit Task(std::coroutine_handle<promise_type> handle) : m_handle(handle) {}
    std::coroutine_handle<promise_type> m_handle;
};

/** co_await Pause { 50 }: goes on after so many milliseconds, from the event loop that runs then. */
struct Pause
{
    int milliseconds = 0;
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<> run) const
    {
        QTimer::singleShot(milliseconds, Qt::PreciseTimer, QCoreApplication::instance(), [run] { run.resume(); });
    }
    void await_resume() const noexcept {}
};

} // namespace stress
