//=========================================================================
// Name:            TciWebSocket.h
// Purpose:         Plain (text frame) WebSocket client used for TCI.
//
// Authors:         SQ9FK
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

#ifndef TCI_WEB_SOCKET_H
#define TCI_WEB_SOCKET_H

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include "websocketpp_config.h"
#include <websocketpp/client.hpp>

#include "TcpConnectionHandler.h"
#include "ThreadedTimer.h"

// A WebSocket client for one connection to a TCI server: TCI is ASCII
// commands in text frames (binary frames carry audio and IQ, which aren't
// used here). The WebSocket protocol runs over TcpConnectionHandler the same
// way SocketIoClient's does.
//
// The handlers are given to the constructor and run on this object's own
// thread, so they should only hand the event over to their owner (e.g. by
// queueing it on the owner's thread).
class TciWebSocket : public TcpConnectionHandler
{
public:
    using OnOpenFn = std::function<void()>;
    using OnCloseFn = std::function<void()>;
    using OnTextFn = std::function<void(std::string const&)>;

    TciWebSocket(OnOpenFn onOpen, OnCloseFn onClose, OnTextFn onTextReceived);
    virtual ~TciWebSocket();

    // Connects to the server, waiting until the TCP connection has been made
    // or has failed; returns whether it was made. onOpen runs later, once the
    // WebSocket handshake completes (and onClose if it doesn't).
    bool open(std::string const& host, int port);

    // Queues one text frame. Dropped if the WebSocket isn't open.
    void sendText(std::string const& text);

    // Sends a close frame (if open) and drops the connection once the server
    // has answered it (or hasn't, in time). The future is ready once the
    // connection's been dropped.
    std::future<void> close();

private:
    using WebSocketClient = websocketpp::client<websocketpp::config::custom_config>;
    using message_ptr = WebSocketClient::message_ptr;

    OnOpenFn onOpenFn_;
    OnCloseFn onCloseFn_;
    OnTextFn onTextFn_;

    WebSocketClient client_;
    WebSocketClient::connection_ptr connection_;
    bool wsOpen_; // only used on the worker thread
    bool tcpConnected_; // only used on the worker thread

    // The futures close() has returned while it waits for the server's close
    // frame; only used on the worker thread.
    std::vector<std::shared_ptr<std::promise<void>>> closePromises_;
    ThreadedTimer closeTimer_;

    virtual void onConnect_() override;
    virtual void onDisconnect_() override;
    virtual void onReceive_(char* buf, int length) override;

    void handleMessage_(websocketpp::connection_hdl const& hdl, message_ptr const& msg);
};

#endif // TCI_WEB_SOCKET_H
