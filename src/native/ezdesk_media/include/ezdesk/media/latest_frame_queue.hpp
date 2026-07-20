#pragma once

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>

namespace ezdesk::media
{

enum class QueuePushResult
{
    accepted,
    dropped_oldest,
    closed,
};

template <typename T>
class LatestFrameQueue final
{
public:
    explicit LatestFrameQueue(const std::size_t capacity)
        : capacity_(capacity == 0 ? 1 : capacity)
    {
    }

    LatestFrameQueue(const LatestFrameQueue&) = delete;
    LatestFrameQueue& operator=(const LatestFrameQueue&) = delete;

    [[nodiscard]] QueuePushResult push(T value)
    {
        std::lock_guard lock(mutex_);
        if (closed_)
        {
            return QueuePushResult::closed;
        }

        auto result = QueuePushResult::accepted;
        if (queue_.size() == capacity_)
        {
            // 远控画面只关心最新状态：拥塞时丢旧帧，避免延迟随队列长度持续增长。
            queue_.pop_front();
            ++dropped_count_;
            result = QueuePushResult::dropped_oldest;
        }

        queue_.push_back(std::move(value));
        condition_.notify_one();
        return result;
    }

    [[nodiscard]] std::optional<T> try_pop()
    {
        std::lock_guard lock(mutex_);
        return pop_unlocked();
    }

    [[nodiscard]] std::optional<T> wait_pop(const std::stop_token stop_token)
    {
        std::unique_lock lock(mutex_);
        condition_.wait(lock, stop_token, [this] { return closed_ || !queue_.empty(); });
        return pop_unlocked();
    }

    void close() noexcept
    {
        std::lock_guard lock(mutex_);
        closed_ = true;
        condition_.notify_all();
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        std::lock_guard lock(mutex_);
        return queue_.size();
    }

    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return capacity_;
    }

    [[nodiscard]] std::uint64_t dropped_count() const noexcept
    {
        std::lock_guard lock(mutex_);
        return dropped_count_;
    }

    [[nodiscard]] bool closed() const noexcept
    {
        std::lock_guard lock(mutex_);
        return closed_;
    }

private:
    [[nodiscard]] std::optional<T> pop_unlocked()
    {
        if (queue_.empty())
        {
            return std::nullopt;
        }

        auto value = std::move(queue_.front());
        queue_.pop_front();
        return value;
    }

    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable_any condition_;
    std::deque<T> queue_;
    std::uint64_t dropped_count_{};
    bool closed_{};
};

} // namespace ezdesk::media
