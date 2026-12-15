//=========================================================================
// Name:            CallbackGate.h
// Purpose:         Lets an object stop callbacks into it, including ones
//                  already queued on another thread, before it goes away.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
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
//=========================================================================

#ifndef CALLBACK_GATE_H
#define CALLBACK_GATE_H

#include <shared_mutex>

// A rig controller can outlive whoever registered its handlers (a controller
// is destroyed off to the side, and a shutdown only waits so long for it), and
// the teardown it has queued still runs them. Clearing the handlers can't help
// with that: the clear can only be queued behind the same teardown. So the
// owner holds one of these in a shared_ptr, has each handler capture it and
// do its work through run(), and calls close() before it goes away.
//
// close() waits for a handler that's running to finish, and from then on run()
// does nothing. Handlers must not block on the thread that calls close().
class CallbackGate
{
public:
    template<typename Fn>
    void run(Fn&& fn)
    {
        std::shared_lock<std::shared_mutex> lk(mtx_);
        if (open_)
        {
            fn();
        }
    }

    void close()
    {
        std::unique_lock<std::shared_mutex> lk(mtx_);
        open_ = false;
    }

private:
    std::shared_mutex mtx_;
    bool open_ = true;
};

#endif // CALLBACK_GATE_H
