//==========================================================================
// Name:            ActionQueue.h
// Purpose:         Runs a queue of actions that an action can re-enter.
// Created:         December 2, 2026
// Authors:         Mooneer Salem
// 
// License:
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU Lesser General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
//  License for more details.
//
//  You should have received a copy of the GNU Lesser General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//==========================================================================

#ifndef ACTION_QUEUE_H
#define ACTION_QUEUE_H

#include <deque>
#include <mutex>
#include <utility>

// Runs the actions in queue, front to back, until it's empty. Each is an
// object whose fn member is called with the object itself (handler.fn(handler)).
// Other threads may add to the queue (holding mtx) while this runs.
//
// An action can end up running this again before it returns: one that pumps
// the event loop (a modal dialog, a Yield) lets the next CallAfter() of this
// run in the middle of it. So each action comes off the queue, under the same
// lock as it's taken, before it runs: left at the front, the nested run would
// call it again (moved from, so an empty std::function), and the outer run
// would then remove the entry after it unrun. The nested run takes the rest
// of the queue, and the outer one stops when it finds the queue empty.
template<typename Handler>
void RunQueuedActions(std::deque<Handler>& queue, std::mutex& mtx)
{
    std::unique_lock<std::mutex> lk(mtx, std::defer_lock);

    while (true)
    {
        lk.lock();
        if (queue.empty())
        {
            return;
        }
        Handler handler = std::move(queue.front());
        queue.pop_front();
        lk.unlock();

        handler.fn(handler);
    }
}

#endif // ACTION_QUEUE_H
