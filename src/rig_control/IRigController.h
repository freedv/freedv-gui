//=========================================================================
// Name:            IRigController.h
// Purpose:         Interface for control of radios.
//
// Authors:         Mooneer Salem
// License:
//
//  All rights reserved.
//
//  This program is free software; you can redistribute it and/or modify
//  it under the terms of the GNU General Public License version 2.1,
//  as published by the Free Software Foundation.  This program is
//  distributed in the hope that it will be useful, but WITHOUT ANY
//  WARRANTY; without even the implied warranty of MERCHANTABILITY or
//  FITNESS FOR A PARTICULAR PURPOSE.  See the GNU General Public
//  License for more details.
//
//  You should have received a copy of the GNU General Public License
//  along with this program; if not, see <http://www.gnu.org/licenses/>.
//
//=========================================================================

#ifndef I_RIG_CONTROLLER_H
#define I_RIG_CONTROLLER_H

#include <string>
#include "EventHandler.h"

class IRigController
{
public:
    virtual ~IRigController() = default;
    
    // Event handlers common across all rig control objects.
    EventHandler<IRigController*, std::string const&> onRigError;
    EventHandler<IRigController*> onRigConnected;
    EventHandler<IRigController*> onRigDisconnected;
    
    virtual void connect() = 0;
    virtual void disconnect() = 0;
    virtual bool isConnected() = 0;

    // Stops this controller reporting anything it does from here on. For an
    // application that has let go of it but still has teardown work (unkey,
    // disconnect) queued on the controller's thread: the results of that work
    // aren't something to hand back to an application that has gone away.
    virtual void stopReporting() = 0;
    
protected:
    IRigController() = default;
};

#endif // I_RIG_CONTROLLER_H
