//=========================================================================
// Name:            FakeTciServer.h
// Purpose:         A fake TCI server on the loopback interface, for tests.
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

#ifndef FAKE_TCI_SERVER_H
#define FAKE_TCI_SERVER_H

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <websocketpp/base64/base64.hpp>
#include <websocketpp/sha1/sha1.hpp>

inline constexpr int IO_TIMEOUT_MS = 5000;

// What an ExpertSDR-like server sends a client that's just connected.
inline const std::string INIT_STATE =
    "protocol:ExpertSDR3,2.1;device:SunSDR2DX;receive_only:false;trx_count:2;channels_count:2;"
    "vfo_limits:10000,30000000;if_limits:-48000,48000;"
    "modulations_list:AM,SAM,DSB,LSB,USB,CW,NFM,DIGL,DIGU,WFM,DRM;"
    "dds:0,14200000;if:0,0,36000;vfo:0,0,14236000;vfo:0,1,14240000;modulation:0,USB;trx:0,false;"
    "dds:1,7100000;vfo:1,0,7177000;modulation:1,LSB;trx:1,false;";

// A WebSocket server for one client at a time, speaking just enough of the
// protocol for TCI (unmasked frames out, masked ones in).
class FakeTciServer
{
public:
    FakeTciServer()
        : listenFd_(socket(AF_INET, SOCK_STREAM, 0))
        , clientFd_(-1)
        , port_(0)
    {
        if (listenFd_ < 0) return;

        int one = 1;
        setsockopt(listenFd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        socklen_t len = sizeof(addr);
        if (bind(listenFd_, (struct sockaddr*)&addr, sizeof(addr)) != 0 ||
            listen(listenFd_, 4) != 0 ||
            getsockname(listenFd_, (struct sockaddr*)&addr, &len) != 0)
        {
            close(listenFd_);
            listenFd_ = -1;
            return;
        }
        port_ = ntohs(addr.sin_port);
    }

    ~FakeTciServer()
    {
        closeClient();
        if (listenFd_ >= 0) close(listenFd_);
    }

    FakeTciServer(FakeTciServer const&) = delete;
    FakeTciServer& operator=(FakeTciServer const&) = delete;

    bool valid() const { return listenFd_ >= 0; }
    int port() const { return port_; }

    // Accepts a client and completes its WebSocket handshake.
    bool acceptWebSocket()
    {
        closeClient();
        received_.clear();
        binaryReceived_.clear();

        struct pollfd pfd = { listenFd_, POLLIN, 0 };
        if (poll(&pfd, 1, IO_TIMEOUT_MS) <= 0) return false;
        clientFd_ = accept(listenFd_, nullptr, nullptr);
        if (clientFd_ < 0) return false;

        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos)
        {
            char c;
            if (!recvExact_(&c, 1) || request.size() > 8192) return false;
            request += c;
        }

        std::string key;
        std::istringstream lines(request);
        std::string line;
        while (std::getline(lines, line))
        {
            const std::string header = "sec-websocket-key:";
            std::string lower = line;
            for (auto& ch : lower) ch = (char)tolower(ch);
            if (lower.compare(0, header.size(), header) == 0)
            {
                key = line.substr(header.size());
                key.erase(0, key.find_first_not_of(" \t"));
                key.erase(key.find_last_not_of(" \t\r") + 1);
            }
        }
        if (key.empty()) return false;

        std::string acceptSrc = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        unsigned char hash[20];
        websocketpp::sha1::calc(acceptSrc.data(), acceptSrc.size(), hash);
        return sendAll_(
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " + websocketpp::base64_encode(hash, sizeof(hash)) + "\r\n\r\n");
    }

    // Accepts a client, then sends it the initial state (and READY if asked).
    bool acceptAndInit(bool sendReady = true)
    {
        return acceptWebSocket() && sendText(INIT_STATE + (sendReady ? "ready;" : ""));
    }

    void closeClient()
    {
        if (clientFd_ >= 0)
        {
            close(clientFd_);
            clientFd_ = -1;
        }
    }

    bool sendText(std::string const& payload)
    {
        return sendFrame_(0x81, payload);
    }

    bool sendBinary(std::string const& payload)
    {
        return sendFrame_(0x82, payload);
    }

    // Waits for the client to send a binary frame. Commands received before
    // it are kept, for expectCommand().
    bool expectBinary(std::string& payload, int timeoutMs = IO_TIMEOUT_MS)
    {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (binaryReceived_.empty())
        {
            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            std::string text;
            if (remaining <= 0)
            {
                std::cout << "[no binary frame] ";
                return false;
            }
            if (recvText_(text, (int)remaining))
            {
                splitInto_(text);
            }
            else if (lastReadWasClose_)
            {
                std::cout << "[closed while waiting for a binary frame] ";
                return false;
            }
        }
        payload = binaryReceived_.front();
        binaryReceived_.erase(binaryReceived_.begin());
        return true;
    }

    // Waits for the client to send the given command (e.g. "trx:0,true;"),
    // case not mattering. Commands received before it are kept in skipped().
    bool expectCommand(std::string const& expected, int timeoutMs = IO_TIMEOUT_MS)
    {
        std::string want = lower_(expected);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (true)
        {
            auto it = std::find(received_.begin(), received_.end(), want);
            if (it != received_.end())
            {
                received_.erase(received_.begin(), it + 1);
                return true;
            }

            auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
            std::string payload;
            if (remaining <= 0 || !recvText_(payload, (int)remaining))
            {
                std::cout << "[did not get \"" << expected << "\"; got";
                for (auto& cmd : received_) std::cout << " \"" << cmd << "\"";
                std::cout << "] ";
                return false;
            }
            splitInto_(payload);
        }
    }

    // Whether the client sends anything (other than a close frame) within
    // the given time.
    bool sendsNothingFor(int timeoutMs)
    {
        if (!received_.empty()) return false;
        std::string payload;
        if (recvText_(payload, timeoutMs))
        {
            std::cout << "[unexpected \"" << payload << "\"] ";
            return false;
        }
        return true;
    }

    // Whether the client closes the connection within the timeout.
    bool clientCloses()
    {
        std::string payload;
        while (recvText_(payload, IO_TIMEOUT_MS))
        {
            // skip
        }
        return lastReadWasClose_;
    }

private:
    int listenFd_;
    int clientFd_;
    int port_;
    std::vector<std::string> received_;
    std::vector<std::string> binaryReceived_;
    bool lastReadWasClose_ = false;

    bool sendFrame_(char firstByte, std::string const& payload)
    {
        std::string frame;
        frame += firstByte;
        if (payload.size() < 126)
        {
            frame += (char)payload.size();
        }
        else if (payload.size() < 65536)
        {
            frame += (char)126;
            frame += (char)((payload.size() >> 8) & 0xFF);
            frame += (char)(payload.size() & 0xFF);
        }
        else
        {
            frame += (char)127;
            for (int shift = 56; shift >= 0; shift -= 8)
            {
                frame += (char)(((uint64_t)payload.size() >> shift) & 0xFF);
            }
        }
        frame += payload;
        return sendAll_(frame);
    }

    static std::string lower_(std::string str)
    {
        for (auto& ch : str) ch = (char)tolower(ch);
        return str;
    }

    void splitInto_(std::string const& payload)
    {
        size_t start = 0;
        size_t end = 0;
        while ((end = payload.find(';', start)) != std::string::npos)
        {
            received_.push_back(lower_(payload.substr(start, end - start + 1)));
            start = end + 1;
        }
    }

    bool sendAll_(std::string const& data)
    {
        size_t sent = 0;
        while (sent < data.size())
        {
            auto rv = ::send(clientFd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
            if (rv <= 0) return false;
            sent += rv;
        }
        return true;
    }

    bool recvExact_(void* buf, size_t len, int timeoutMs = IO_TIMEOUT_MS)
    {
        char* ptr = (char*)buf;
        while (len > 0)
        {
            struct pollfd pfd = { clientFd_, POLLIN, 0 };
            if (poll(&pfd, 1, timeoutMs) <= 0) return false;
            auto rv = recv(clientFd_, ptr, len, 0);
            if (rv <= 0) return false;
            ptr += rv;
            len -= rv;
        }
        return true;
    }

    // The next text frame from the client, unmasked. Binary frames on the way
    // are kept in binaryReceived_. False on timeout, EOF or a close frame
    // (lastReadWasClose_ says which). A close frame is answered, and the
    // connection then closed, as a real server does.
    bool recvText_(std::string& payload, int timeoutMs)
    {
        lastReadWasClose_ = false;
        if (clientFd_ < 0)
        {
            // Already closed.
            lastReadWasClose_ = true;
            return false;
        }
        while (true)
        {
            unsigned char header[2];
            if (!recvExact_(header, 2, timeoutMs))
            {
                // EOF counts as the client going away too.
                char c;
                lastReadWasClose_ = recv(clientFd_, &c, 1, MSG_DONTWAIT) == 0;
                return false;
            }
            int opcode = header[0] & 0x0F;
            bool masked = (header[1] & 0x80) != 0;
            uint64_t length = header[1] & 0x7F;
            if (length == 126 || length == 127)
            {
                unsigned char ext[8];
                int extLen = (length == 126) ? 2 : 8;
                if (!recvExact_(ext, extLen, timeoutMs)) return false;
                length = 0;
                for (int i = 0; i < extLen; i++) length = (length << 8) | ext[i];
            }
            unsigned char mask[4] = { 0, 0, 0, 0 };
            if (masked && !recvExact_(mask, 4, timeoutMs)) return false;
            std::string data(length, '\0');
            if (length > 0 && !recvExact_(&data[0], length, timeoutMs)) return false;
            for (size_t i = 0; i < data.size(); i++) data[i] ^= mask[i % 4];

            if (opcode == 0x8)
            {
                sendFrame_((char)0x88, data.substr(0, 2));
                closeClient();
                lastReadWasClose_ = true;
                return false;
            }
            if (opcode == 0x1)
            {
                payload = data;
                return true;
            }
            if (opcode == 0x2)
            {
                binaryReceived_.push_back(data);
            }
        }
    }
};

#endif // FAKE_TCI_SERVER_H
