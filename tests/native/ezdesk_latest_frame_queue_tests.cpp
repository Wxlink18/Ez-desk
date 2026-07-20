#include "ezdesk/media/latest_frame_queue.hpp"

#include <cstdlib>
#include <iostream>
#include <memory>

int main()
{
    ezdesk::media::LatestFrameQueue<std::unique_ptr<int>> queue(2);
    if (queue.push(std::make_unique<int>(1)) != ezdesk::media::QueuePushResult::accepted ||
        queue.push(std::make_unique<int>(2)) != ezdesk::media::QueuePushResult::accepted ||
        queue.push(std::make_unique<int>(3)) != ezdesk::media::QueuePushResult::dropped_oldest)
    {
        std::cerr << "Queue push policy is invalid.\n";
        return EXIT_FAILURE;
    }
    if (queue.size() != 2 || queue.dropped_count() != 1)
    {
        std::cerr << "Queue metrics are invalid.\n";
        return EXIT_FAILURE;
    }

    auto second = queue.try_pop();
    auto third = queue.try_pop();
    if (!second || !third || !*second || !*third || **second != 2 || **third != 3 || queue.try_pop())
    {
        std::cerr << "Queue did not preserve the newest frames.\n";
        return EXIT_FAILURE;
    }

    queue.close();
    if (!queue.closed() || queue.push(std::make_unique<int>(4)) != ezdesk::media::QueuePushResult::closed)
    {
        std::cerr << "Closed queue accepted a frame.\n";
        return EXIT_FAILURE;
    }

    ezdesk::media::LatestFrameQueue<int> waiting_queue(1);
    waiting_queue.close();
    if (waiting_queue.wait_pop({}))
    {
        std::cerr << "Closed empty queue returned a value.\n";
        return EXIT_FAILURE;
    }

    std::cout << "Latest-frame queue tests passed.\n";
    return EXIT_SUCCESS;
}
