//=========================================================================
// Name:            TciWebSocket.cpp
// Purpose:         WebSocket client used for TCI.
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

#include <memory>
#include <sstream>

#include "TciWebSocket.h"
#include "logging/ulog.h"

// How long close() waits for the server to answer the close frame.
static constexpr int TCI_CLOSE_TIMEOUT_MS = 1000;

TciWebSocket::TciWebSocket(OnOpenFn onOpen, OnCloseFn onClose, OnTextFn onTextReceived, OnBinaryFn onBinaryReceived)
    : onOpenFn_(std::move(onOpen))
    , onCloseFn_(std::move(onClose))
    , onTextFn_(std::move(onTextReceived))
    , onBinaryFn_(std::move(onBinaryReceived))
    , wsOpen_(false)
    , tcpConnected_(false)
    , closeTimer_(TCI_CLOSE_TIMEOUT_MS, [this](ThreadedTimer&) {
        enqueue_([this]() {
            if (!closePromises_.empty())
            {
                log_warn("TCI server %s port %d didn't answer the close frame, dropping the connection", host_.c_str(), port_);
                disconnect();
            }
        });
    }, false)
{
    // websocketpp: only log connections coming and going.
    client_.clear_access_channels(websocketpp::log::alevel::all);
    client_.set_access_channels(websocketpp::log::alevel::connect);
    client_.set_access_channels(websocketpp::log::alevel::disconnect);
    client_.set_access_channels(websocketpp::log::alevel::app);
}

TciWebSocket::~TciWebSocket()
{
    // Its callback queues work on this object.
    closeTimer_.stop();

    // Nothing is to be passed on to the owner from here on: it may be going
    // away too.
    enqueue_([this]() {
        onOpenFn_ = nullptr;
        onCloseFn_ = nullptr;
        onTextFn_ = nullptr;
        onBinaryFn_ = nullptr;
    });

    enableReconnect_.store(false, std::memory_order_relaxed);
    auto fut = disconnect();
    fut.wait();

    waitForAllTasksComplete_();
}

bool TciWebSocket::open(std::string const& host, int port)
{
    // The future is ready once the connection attempt is over. If it was
    // made, onConnect_() has been queued by then; the task queued below runs
    // after it, so it sees the result.
    connect(host.c_str(), port, false).wait();

    auto prom = std::make_shared<std::promise<bool>>();
    auto fut = prom->get_future();
    enqueue_([this, prom]() {
        prom->set_value(tcpConnected_);
    });
    return fut.get();
}

void TciWebSocket::sendText(std::string const& text)
{
    enqueue_([this, text]() {
        if (connection_ && wsOpen_)
        {
            auto ec = connection_->send(text, websocketpp::frame::opcode::text);
            if (ec)
            {
                log_warn("could not send \"%s\" to TCI server: %s", text.c_str(), ec.message().c_str());
            }
        }
    });
}

void TciWebSocket::sendBinary(std::string data)
{
    enqueue_([this, data = std::move(data)]() {
        if (connection_ && wsOpen_)
        {
            auto ec = connection_->send(data, websocketpp::frame::opcode::binary);
            if (ec)
            {
                log_warn("could not send %d bytes of audio to TCI server: %s", (int)data.size(), ec.message().c_str());
            }
        }
    });
}

std::future<void> TciWebSocket::close()
{
    auto prom = std::make_shared<std::promise<void>>();
    auto fut = prom->get_future();
    enqueue_([this, prom]() {
        if (!closePromises_.empty())
        {
            // Already waiting for the server: done along with that.
            closePromises_.push_back(prom);
            return;
        }

        if (connection_ && wsOpen_)
        {
            wsOpen_ = false;

            // The connection's dropped once the server has answered the close
            // frame and closed it (as a WebSocket client leaves that to the
            // server), by which time everything it sent before has been read;
            // or after TCI_CLOSE_TIMEOUT_MS if it doesn't. Dropping it before
            // that would leave the echoes of the last commands unread, and a
            // socket closed with unread data is reset (on Windows at least),
            // which can make the server lose the commands sent just before
            // the close frame, e.g. restoring the radio's mode.
            websocketpp::lib::error_code ec;
            connection_->close(websocketpp::close::status::normal, "", ec);
            if (!ec && tcpConnected_)
            {
                closePromises_.push_back(prom);
                closeTimer_.start();
                return;
            }
        }
        wsOpen_ = false;

        // Both queued, in this order, behind anything already written. (The
        // future disconnect() returns can't be waited for on this thread.)
        auto disconnectFut = disconnect();
        (void)disconnectFut;
        enqueue_([prom]() { prom->set_value(); });
    });
    return fut;
}

void TciWebSocket::onConnect_()
{
    tcpConnected_ = true;
    wsOpen_ = false;

    client_.set_message_handler([this](websocketpp::connection_hdl const& hdl, message_ptr const& msg) {
        handleMessage_(hdl, msg);
    });

    client_.set_open_handler([this](websocketpp::connection_hdl const&) {
        wsOpen_ = true;
        if (onOpenFn_)
        {
            onOpenFn_();
        }
    });

    // The handshake failed (e.g. what's listening isn't a TCI server).
    client_.set_fail_handler([this](websocketpp::connection_hdl const&) {
        log_warn("WebSocket handshake with TCI server %s port %d failed", host_.c_str(), port_);
        disconnect();
    });

    // The server closed the WebSocket.
    client_.set_close_handler([this](websocketpp::connection_hdl const&) {
        log_info("TCI server %s port %d closed the connection", host_.c_str(), port_);
        disconnect();
    });

    client_.set_write_handler([this](websocketpp::connection_hdl const&, char const *buf, size_t len) {
        send(buf, (int)len);
        return websocketpp::lib::error_code();
    });

    // An IPv6 address has to be in brackets in a URI.
    std::stringstream ss;
    ss << "ws://";
    if (host_.find(':') != std::string::npos && host_.front() != '[')
    {
        ss << "[" << host_ << "]";
    }
    else
    {
        ss << host_;
    }
    ss << ":" << port_ << "/";

    websocketpp::lib::error_code ec;
    connection_ = client_.get_connection(ss.str(), ec);
    if (!connection_)
    {
        log_warn("could not create the WebSocket connection to %s: %s", ss.str().c_str(), ec.message().c_str());
        disconnect();
        return;
    }
    client_.connect(connection_);
}

void TciWebSocket::onDisconnect_()
{
    tcpConnected_ = false;
    wsOpen_ = false;

    if (connection_)
    {
        // Ends the websocketpp connection; anything it reports back (e.g. a
        // failed handshake) only queues another disconnect, which does
        // nothing now that the socket's closed.
        auto conn = connection_;
        connection_.reset();
        conn->eof();
    }

    if (onCloseFn_)
    {
        onCloseFn_();
    }

    // Anything waiting in close() is done (queued, so that's once this
    // disconnect has finished).
    if (!closePromises_.empty())
    {
        closeTimer_.stop();
        auto proms = std::move(closePromises_);
        closePromises_.clear();
        enqueue_([proms]() {
            for (auto& prom : proms)
            {
                prom->set_value();
            }
        });
    }
}

void TciWebSocket::onReceive_(char* buf, int length)
{
    if (connection_)
    {
        connection_->read_some(buf, length);
    }
}

void TciWebSocket::handleMessage_(websocketpp::connection_hdl const&, message_ptr const& msg)
{
    auto opcode = msg->get_opcode();
    if (opcode == websocketpp::frame::opcode::text && onTextFn_)
    {
        onTextFn_(msg->get_payload());
    }
    else if (opcode == websocketpp::frame::opcode::binary && onBinaryFn_)
    {
        onBinaryFn_(msg->get_payload());
    }
}
