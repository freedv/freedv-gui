//=========================================================================
// Name:            TciSession.h
// Purpose:         A connection to a TCI server, shared by everything in
//                  FreeDV that uses that server.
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

#ifndef TCI_SESSION_H
#define TCI_SESSION_H

#include <atomic>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <vector>

#include "ThreadedObject.h"
#include "ThreadedTimer.h"

class TciWebSocket;

// One WebSocket connection to a TCI server (an SDR program such as
// ExpertSDR, Thetis or AetherSDR, or a server for another radio), shared by
// its clients: TCI servers may only act on some things (e.g. audio sent to
// be transmitted) when they come from the connection that keyed the radio,
// so everything talking to a server goes through one connection.
//
// The connection's made when the first client attaches and closed when the
// last one detaches. A server sends its state (frequencies, modes, ...)
// once, when a client connects, then changes as they happen; the session
// keeps that state, so a client attaching later is told it as well.
class TciSession : public ThreadedObject
{
public:
    // A command as sent over TCI: "name:arg1,arg2,...;".
    struct Command
    {
        std::string name; // lower case
        std::vector<std::string> args;
    };

    // Something using the session. Its handlers are called on the session's
    // thread, so they should only hand the event over (e.g. by queueing it
    // on the client's own thread) and never wait for the session.
    class Client
    {
    public:
        virtual ~Client() = default;

        // The connection is up and the server has said its state, each of
        // the commands carrying it having been passed to onTciCommand().
        virtual void onTciReady() = 0;

        // A command from the server, once it's ready (or as part of its
        // state, before onTciReady()).
        virtual void onTciCommand(Command const& cmd) = 0;

        // The connection couldn't be made, or was lost. The client has been
        // detached.
        virtual void onTciClosed(std::string const& error) = 0;

        // A binary (audio) frame from the server, once it's ready.
        virtual void onTciBinary(std::string const& frame) { (void)frame; }

        // The transceiver whose audio the client wants streamed (-1 for
        // none), and whether it sends that transceiver audio to transmit.
        // Neither may change while the client is attached.
        virtual int tciAudioTrx() const { return -1; }
        virtual bool tciSendsTxAudio() const { return false; }
    };

    // The audio format asked of the server, for every stream.
    static constexpr int AUDIO_SAMPLE_RATE = 48000;
    static constexpr int AUDIO_FRAME_SAMPLES = 960; // 20 ms

    // The session for a server, shared with anything else using it. It's
    // not connected until a client attaches.
    static std::shared_ptr<TciSession> Get(std::string const& host, int port);

    virtual ~TciSession();

    TciSession(TciSession const&) = delete;
    TciSession& operator=(TciSession const&) = delete;

    std::string const& host() const { return host_; }
    int port() const { return port_; }

    // Adds a client, connecting to the server if it's the only one. It's
    // told once the server's ready (straight away if it already is).
    void attach(Client* client);

    // Removes a client; nothing's passed to it once the future is ready.
    // The connection's closed when the last client goes, after anything
    // queued to be sent so far.
    std::future<void> detach(Client* client);

    // Queues a command (or several) to be sent. Dropped if not connected.
    void sendText(std::string const& text);

    // Queues a binary (audio) frame to be sent. Dropped if not connected.
    void sendBinary(std::string data);

    // Whether a client attached now sends audio for the transceiver to
    // transmit, so that it should be keyed with TCI as the audio source.
    // Can be called from any thread.
    bool hasTxAudio(int trx);

    // Takes the complete commands off the front of what's been received,
    // leaving any incomplete one in the buffer.
    static std::vector<Command> ParseCommands(std::string& buffer);

private:
    enum class State
    {
        Disconnected,
        Connecting,
        Ready,
    };

    // Use Get().
    TciSession(std::string host, int port);

    std::string host_;
    int port_;

    // Only used on this object's thread, except where noted.
    State state_;
    // Changes with every connection made and dropped. Checked when an event
    // from the socket or the connect timer is run on this thread, to drop
    // events from a connection that's since gone. Only written on this
    // thread, and relaxed: the only other read is by the timer, which is
    // started after the change, so nothing more is needed.
    std::atomic<uint64_t> generation_;
    std::unique_ptr<TciWebSocket> ws_;
    bool wsOpen_;
    std::string rxBuffer_;
    std::vector<Client*> clients_;
    std::vector<Command> stateCache_;
    std::set<int> audioStarted_; // transceivers whose audio's been asked for
    bool audioFormatSet_;

    std::mutex txAudioMutex_;
    std::map<int, int> txAudioClients_; // per transceiver; guarded by txAudioMutex_

    ThreadedTimer connectTimer_;

    void attachImpl_(Client* client);
    void detachImpl_(Client* client);
    void connectImpl_();

    void onWsOpen_();
    void onWsClose_();
    void onWsText_(std::string const& text);
    void onWsBinary_(std::string const& data);
    void onConnectTimeout_();

    void onReady_();
    void tellReady_(Client* client);
    void cacheCommand_(Command const& cmd);
    void updateAudio_();
    void noteTxAudio_(Client* client, int change);
    void fail_(std::string const& error);
    void dropConnection_();
};

#endif // TCI_SESSION_H
