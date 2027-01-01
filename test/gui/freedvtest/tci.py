"""A TCI server for FreeDV to control during tests, standing in for SDR
software such as ExpertSDR or Thetis: a WebSocket server on the loopback
interface speaking just enough of TCI (Transceiver Control Interface).

    with TciServer() as radio:
        # FreeDV set up with /Rig/UseTCI = 1, /Rig/TCIHost = "127.0.0.1" and
        # /Rig/TCIPort = radio.port
        ...
        assert radio.frequency() == 14236000

It has one transceiver (0) on 20m in USB, which its clients are told about
when they connect, and it answers each command a client sends by telling
every client the new state, as TCI servers do.
"""

import base64
import hashlib
import socket
import struct
import threading
import time

_WEBSOCKET_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

_OP_TEXT = 0x1
_OP_BINARY = 0x2
_OP_CLOSE = 0x8
_OP_PING = 0x9
_OP_PONG = 0xA


class TciError(Exception):
    pass


class _Client:
    """One client's connection: reads its frames on a thread of its own."""

    def __init__(self, server, connection):
        self._server = server
        self._connection = connection
        self._send_lock = threading.Lock()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self):
        self._thread.start()

    def close(self):
        try:
            self._connection.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self._connection.close()

    def send_text(self, text):
        self._send_frame(_OP_TEXT, text.encode())

    def _send_frame(self, opcode, payload):
        header = bytes([0x80 | opcode])
        if len(payload) < 126:
            header += bytes([len(payload)])
        elif len(payload) < 65536:
            header += bytes([126]) + struct.pack(">H", len(payload))
        else:
            header += bytes([127]) + struct.pack(">Q", len(payload))
        with self._send_lock:
            try:
                self._connection.sendall(header + payload)
            except OSError:
                pass

    def _recv_exactly(self, count):
        data = b""
        while len(data) < count:
            chunk = self._connection.recv(count - len(data))
            if not chunk:
                raise ConnectionError("closed")
            data += chunk
        return data

    def _handshake(self):
        request = b""
        while b"\r\n\r\n" not in request:
            chunk = self._connection.recv(4096)
            if not chunk:
                raise ConnectionError("closed during the handshake")
            request += chunk
        key = None
        for line in request.decode(errors="replace").split("\r\n"):
            name, _, value = line.partition(":")
            if name.strip().lower() == "sec-websocket-key":
                key = value.strip()
        if key is None:
            raise ConnectionError("not a WebSocket request")
        accept = base64.b64encode(hashlib.sha1((key + _WEBSOCKET_GUID).encode()).digest()).decode()
        self._connection.sendall((
            "HTTP/1.1 101 Switching Protocols\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())

    def _run(self):
        try:
            if self._server.silent:
                while self._connection.recv(4096):
                    pass
                return
            self._handshake()
            self._server._on_connected(self)
            text = ""
            while True:
                first, second = self._recv_exactly(2)
                opcode = first & 0x0F
                length = second & 0x7F
                if length == 126:
                    length = struct.unpack(">H", self._recv_exactly(2))[0]
                elif length == 127:
                    length = struct.unpack(">Q", self._recv_exactly(8))[0]
                mask = self._recv_exactly(4) if second & 0x80 else b"\0\0\0\0"
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(self._recv_exactly(length)))
                if opcode == _OP_CLOSE:
                    self._send_frame(_OP_CLOSE, payload[:2])
                    break
                if opcode == _OP_PING:
                    self._send_frame(_OP_PONG, payload)
                elif opcode == _OP_TEXT:
                    text += payload.decode(errors="replace")
                    while ";" in text:
                        command, _, text = text.partition(";")
                        if command.strip():
                            self._server._on_command(self, command.strip())
        except (OSError, ConnectionError):
            pass
        finally:
            self._server._on_disconnected(self)
            self.close()


class TciServer:
    """Runs a TCI server for the duration of a "with" block."""

    def __init__(self):
        self._listener = None
        self._accept_thread = None
        self._lock = threading.Lock()
        self._clients = []
        self.port = None
        self._frequency = 14236000
        self._mode = "USB"
        self._transmitting = False
        self.commands = []
        self.connections = 0
        # Set to have it answer PTT on by saying PTT is still off, as a
        # server that won't key the radio might.
        self.refuse_ptt = False
        # Set to have it say PTT is still as it was before saying it has
        # changed, as some servers do while getting ready to transmit.
        self.report_old_state_first = False
        # What it says it is.
        self.device = "FreeDVTest"
        self.trx_count = 1
        # Set to have it accept connections but never say anything, as
        # something that isn't a TCI server might.
        self.silent = False

    def __enter__(self):
        self.start()
        return self

    def __exit__(self, exc_type, exc_value, traceback):
        self.stop()
        return False

    def start(self):
        """Starts listening (again, after stop(), on the same port)."""
        self._listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._listener.bind(("127.0.0.1", self.port or 0))
        self.port = self._listener.getsockname()[1]
        self._listener.listen(5)
        self._accept_thread = threading.Thread(target=self._accept, args=(self._listener,), daemon=True)
        self._accept_thread.start()

    def stop(self):
        """Stops the server and drops its clients, as if the SDR software had
        been closed."""
        if self._listener is not None:
            try:
                self._listener.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self._listener.close()
            self._listener = None
            self._accept_thread.join(timeout=5)
        with self._lock:
            clients = list(self._clients)
        for client in clients:
            client.close()

    def _accept(self, listener):
        while True:
            try:
                connection, _ = listener.accept()
            except OSError:
                return
            _Client(self, connection).start()

    # -----------------------------------------------------------------------
    # What clients see and do
    # -----------------------------------------------------------------------

    def _state(self):
        return ("vfo:0,0,%d;modulation:0,%s;trx:0,%s;"
                % (self._frequency, self._mode, "true" if self._transmitting else "false"))

    def _on_connected(self, client):
        with self._lock:
            self._clients.append(client)
            self.connections += 1
            state = self._state()
        client.send_text("protocol:ExpertSDR3,2.1;device:%s;receive_only:false;trx_count:%d;"
                         "channels_count:2;vfo_limits:10000,30000000;"
                         "modulations_list:AM,LSB,USB,CW,NFM,DIGL,DIGU;" % (self.device, self.trx_count) + state)
        client.send_text("ready;")

    def _on_disconnected(self, client):
        with self._lock:
            if client in self._clients:
                self._clients.remove(client)

    def _broadcast(self, text):
        with self._lock:
            clients = list(self._clients)
        for client in clients:
            client.send_text(text)

    def _on_command(self, client, command):
        name, _, args = command.partition(":")
        name = name.strip().lower()
        args = [arg.strip() for arg in args.split(",")] if args else []
        with self._lock:
            self.commands.append(command)
        if name == "vfo" and len(args) >= 3 and args[0] == "0" and args[1] == "0":
            with self._lock:
                self._frequency = int(args[2])
            self._broadcast("vfo:0,0,%s;" % args[2])
        elif name == "modulation" and len(args) >= 2 and args[0] == "0":
            with self._lock:
                self._mode = args[1].upper()
            self._broadcast("modulation:0,%s;" % args[1])
        elif name == "trx" and len(args) >= 2 and args[0] == "0":
            if self.refuse_ptt and args[1].lower() == "true":
                self._broadcast("trx:0,false;")
                return
            with self._lock:
                was_transmitting = self._transmitting
                self._transmitting = args[1].lower() == "true"
            if self.report_old_state_first:
                self._broadcast("trx:0,%s;" % ("true" if was_transmitting else "false"))
                time.sleep(0.3)
            self._broadcast("trx:0,%s;" % args[1].lower())

    # -----------------------------------------------------------------------
    # For the tests
    # -----------------------------------------------------------------------

    def connected(self):
        """How many clients are connected now."""
        with self._lock:
            return len(self._clients)

    def frequency(self):
        with self._lock:
            return self._frequency

    def mode(self):
        with self._lock:
            return self._mode

    def transmitting(self):
        with self._lock:
            return self._transmitting

    def received(self, name):
        """The commands of the given name that clients have sent."""
        with self._lock:
            return [c for c in self.commands if c.partition(":")[0].strip().lower() == name]

    def set_frequency(self, frequency_hz):
        """Changes frequency, as turning the SDR software's dial would."""
        with self._lock:
            self._frequency = frequency_hz
        self._broadcast("vfo:0,0,%d;" % frequency_hz)

    def set_mode(self, mode):
        """Changes mode, as the SDR software's mode buttons would."""
        with self._lock:
            self._mode = mode
        self._broadcast("modulation:0,%s;" % mode)

    def wait_until_connected(self, timeout=15):
        deadline = time.monotonic() + timeout
        while self.connected() == 0:
            if time.monotonic() > deadline:
                raise TciError("Nothing connected to the TCI server")
            time.sleep(0.1)
