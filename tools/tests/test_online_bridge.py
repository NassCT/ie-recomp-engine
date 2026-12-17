"""Unit, ASan/UBSan, log-hygiene, and live loopback WebSocket integration tests for IE1 online bridge (roadmap 5.2 & 5.3).

Compiles runtime/src/online_bridge.cpp with tools/tests/cpp/online_bridge_test.cpp (C++20, -Werror)
and verifies:
  1. Strict Solo dormancy (zero heap allocations, zero sockets, zero threads when env vars are unset).
  2. Server URL security validation (wss:// required, loopback ws:// allowed, remote ws:// and
     localhost.evil.* rejected).
  3. Clean-room SHA-1, Base64, CSPRNG, RFC 6455 handshake vector, client masking, fragmentation,
     and 64 KiB max frame cap.
  4. Exact JSON codec round-trips and golden wire parity for all 28 ClientMessage and 35
     ServerMessage variants (including 6 chat languages and 5.3 real-time PvP match frames)
     matching ie-recomp-server/crates/ie-protocol v1.
  5. RemotePlayerTracker linear interpolation, teleport snap, stale eviction, and player cap.
  6. MatchSessionClient deterministic FNV-1a 60-tick checkpoints, DS 256x192 stylus clamping,
     bounded relay ring buffer, desync warning tracking, spectator mode, and reconnect replay.
  7. Static and runtime RecompLauncher log hygiene (no forbidden trigger words or ticket leaks).
  8. Live loopback RFC 6455 integration test (overworld + real-time PvP match) against a real
     Python WebSocket server speaking ie-protocol v1 JSON frames.
  9. Full C++ unit suite under AddressSanitizer + UndefinedBehaviorSanitizer (enforced when
     NTR_REQUIRE_ASAN=1).
"""
import base64
import hashlib
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"


def _compiler() -> str | None:
    for name in ("c++", "g++", "clang++"):
        if shutil.which(name):
            return name
    return None


def _supports_asan_ubsan(compiler: str) -> bool:
    if os.name == "nt":
        return False
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        exe = Path(tmp) / "probe"
        src.write_text("int main() { return 0; }\n", encoding="utf-8")
        build = subprocess.run(
            [compiler, "-std=c++20", "-fsanitize=address,undefined", str(src), "-o", str(exe)],
            capture_output=True,
            text=True,
        )
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


def _recv_exact(conn: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = conn.recv(n - len(buf))
        if not chunk:
            raise EOFError("unexpected EOF on loopback socket")
        buf.extend(chunk)
    return bytes(buf)


def _ws_read_client_frame(conn: socket.socket) -> tuple[int, bytes]:
    hdr = _recv_exact(conn, 2)
    b0, b1 = hdr[0], hdr[1]
    fin = (b0 & 0x80) != 0
    opcode = b0 & 0x0F
    masked = (b1 & 0x80) != 0
    if not fin:
        raise AssertionError("expected FIN=1 on client frame")
    if not masked:
        raise AssertionError("RFC 6455 violation: client frame MUST be masked")
    length = b1 & 0x7F
    if length == 126:
        length = struct.unpack("!H", _recv_exact(conn, 2))[0]
    elif length == 127:
        length = struct.unpack("!Q", _recv_exact(conn, 8))[0]
    mask_key = _recv_exact(conn, 4)
    raw = _recv_exact(conn, length)
    payload = bytes(raw[i] ^ mask_key[i & 3] for i in range(length))
    return opcode, payload


def _ws_send_server_frame(conn: socket.socket, opcode: int, payload: bytes) -> None:
    out = bytearray()
    out.append(0x80 | (opcode & 0x0F))
    n = len(payload)
    if n <= 125:
        out.append(n)
    elif n <= 65535:
        out.append(126)
        out.extend(struct.pack("!H", n))
    else:
        out.append(127)
        out.extend(struct.pack("!Q", n))
    out.extend(payload)
    conn.sendall(out)


def _ws_send_json(conn: socket.socket, obj: dict) -> None:
    _ws_send_server_frame(conn, 0x1, json.dumps(obj, separators=(",", ":")).encode("utf-8"))


class _LoopbackIeProtocolServer:
    """Minimal RFC 6455 WebSocket server speaking ie-protocol v1 on 127.0.0.1:0."""

    def __init__(self, expected_ticket: str) -> None:
        self.expected_ticket = expected_ticket
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(1)
        self.sock.settimeout(10.0)
        self.port = self.sock.getsockname()[1]
        self.events: dict[str, bool] = {
            "handshake": False,
            "hello": False,
            "ws_pong": False,
            "move": False,
            "chat": False,
            "ping": False,
            "match_challenge": False,
            "match_frame": False,
            "match_goal": False,
            "match_phase": False,
            "close": False,
        }
        self.error: str | None = None
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> None:
        self._thread.start()

    def join(self, timeout: float = 10.0) -> None:
        self._thread.join(timeout=timeout)
        self.sock.close()

    def _run(self) -> None:
        try:
            conn, _ = self.sock.accept()
            with conn:
                conn.settimeout(8.0)
                # 1. Read HTTP/1.1 upgrade request headers.
                raw_req = bytearray()
                while b"\r\n\r\n" not in raw_req:
                    chunk = conn.recv(4096)
                    if not chunk:
                        raise EOFError("closed during handshake")
                    raw_req.extend(chunk)
                    if len(raw_req) > 8192:
                        raise AssertionError("oversized HTTP request")

                req_text = raw_req.split(b"\r\n\r\n", 1)[0].decode("ascii")
                lines = req_text.split("\r\n")
                if not lines[0].startswith("GET /v1/online/ws HTTP/1.1"):
                    raise AssertionError(f"unexpected request line: {lines[0]}")
                headers = {}
                for line in lines[1:]:
                    k, v = line.split(":", 1)
                    headers[k.strip().lower()] = v.strip()
                if headers.get("upgrade", "").lower() != "websocket":
                    raise AssertionError("bad Upgrade header")
                if "upgrade" not in headers.get("connection", "").lower():
                    raise AssertionError("bad Connection header")
                if headers.get("sec-websocket-version") != "13":
                    raise AssertionError("bad Sec-WebSocket-Version")
                client_key = headers["sec-websocket-key"]
                accept = base64.b64encode(
                    hashlib.sha1((client_key + WS_GUID).encode("ascii")).digest()
                ).decode("ascii")
                resp = (
                    "HTTP/1.1 101 Switching Protocols\r\n"
                    "Upgrade: websocket\r\n"
                    "Connection: Upgrade\r\n"
                    f"Sec-WebSocket-Accept: {accept}\r\n\r\n"
                ).encode("ascii")
                conn.sendall(resp)
                self.events["handshake"] = True

                # 2. Expect ClientMessage::Hello as first WebSocket frame.
                op, payload = _ws_read_client_frame(conn)
                if op != 0x1:
                    raise AssertionError(f"expected Text frame for Hello, got opcode {op}")
                hello = json.loads(payload.decode("utf-8"))
                if hello.get("type") != "hello":
                    raise AssertionError(f"expected hello, got {hello}")
                if hello.get("protocol_version") != 1:
                    raise AssertionError(f"unexpected protocol_version: {hello}")
                if hello.get("ticket") != self.expected_ticket:
                    raise AssertionError("ticket mismatch")
                if not hello.get("engine_version"):
                    raise AssertionError("empty engine_version")
                self.events["hello"] = True

                # 3. Send Welcome, PresenceSnapshot, and an RFC 6455 Ping control frame.
                _ws_send_json(conn, {
                    "type": "welcome",
                    "character_id": "char-live-1",
                    "name": "Mark",
                    "cartridge": "YEEF",
                    "map_id": 1,
                    "channel_id": 1,
                    "online_players": 2,
                    "max_players": 200,
                    "chat_restricted_by_age": False,
                })
                _ws_send_json(conn, {
                    "type": "presence_snapshot",
                    "map_id": 1,
                    "channel_id": 1,
                    "players": [{
                        "character_id": "char-peer-2",
                        "name": "Axel",
                        "cartridge": "YEEP",
                        "map_id": 1,
                        "channel_id": 1,
                        "x": 5.0,
                        "y": 0.0,
                        "z": 2.0,
                        "dir": 1,
                        "anim": 0,
                        "busy": False,
                    }],
                })
                _ws_send_server_frame(conn, 0x9, b"hb")

                # 4. Handle client frames until clean WebSocket Close.
                while True:
                    op, payload = _ws_read_client_frame(conn)
                    if op == 0xA:
                        if payload != b"hb":
                            raise AssertionError(f"WS Pong payload mismatch: {payload!r}")
                        self.events["ws_pong"] = True
                    elif op == 0x8:
                        if len(payload) >= 2:
                            code = struct.unpack("!H", payload[:2])[0]
                            if code != 1000:
                                raise AssertionError(f"expected close code 1000, got {code}")
                        self.events["close"] = True
                        break
                    elif op == 0x1:
                        msg = json.loads(payload.decode("utf-8"))
                        mtype = msg.get("type")
                        if mtype == "move":
                            if msg["map_id"] != 1 or abs(msg["x"] - 12.25) > 1e-4:
                                raise AssertionError(f"unexpected move: {msg}")
                            self.events["move"] = True
                            _ws_send_json(conn, {
                                "type": "player_moved",
                                "character_id": "char-peer-2",
                                "name": "Axel",
                                "cartridge": "YEEP",
                                "map_id": 1,
                                "channel_id": 1,
                                "x": 15.5,
                                "y": 0.0,
                                "z": 3.25,
                                "dir": 3,
                                "anim": 1,
                                "busy": False,
                            })
                        elif mtype == "chat":
                            if msg["channel"] != {"kind": "local", "map_id": 1}:
                                raise AssertionError(f"unexpected chat channel: {msg}")
                            self.events["chat"] = True
                            _ws_send_json(conn, {
                                "type": "chat_message",
                                "id": "msg-live-1",
                                "channel": msg["channel"],
                                "from_character_id": "char-live-1",
                                "from_name": "Mark",
                                "text": msg["text"],
                                "sent_at_ms": 1765850000999,
                            })
                        elif mtype == "ping":
                            if msg["seq"] != 777:
                                raise AssertionError(f"unexpected ping seq: {msg}")
                            self.events["ping"] = True
                            _ws_send_json(conn, {
                                "type": "pong",
                                "seq": msg["seq"],
                                "server_time_ms": 1765850001000,
                            })
                        elif mtype == "match_challenge":
                            if msg.get("target_character_id") != "char-peer-2":
                                raise AssertionError(f"unexpected match_challenge: {msg}")
                            self.events["match_challenge"] = True
                            _ws_send_json(conn, {
                                "type": "match_session_started",
                                "session": {
                                    "match_id": "match-live-loopback",
                                    "rng_seed": 123456789012345,
                                    "mode": "friendly",
                                    "rated": False,
                                    "home_character_id": "char-live-1",
                                    "home_name": "Mark",
                                    "home_cartridge": "YEEF",
                                    "away_character_id": "char-peer-2",
                                    "away_name": "Axel",
                                    "away_cartridge": "YEEP",
                                    "phase": "second_half",
                                    "score_home": 0,
                                    "score_away": 0,
                                    "tick": 0,
                                    "spectator_count": 0,
                                    "home_connected": True,
                                    "away_connected": True,
                                    "started_at_ms": 1765850002000,
                                },
                                "your_side": "home",
                            })
                        elif mtype == "match_frame":
                            if (
                                msg.get("match_id") != "match-live-loopback"
                                or msg.get("seq") != 1
                                or msg.get("tick") != 60
                                or msg.get("input_bits") != 0x001F
                                or msg.get("stylus_x") != 255
                                or msg.get("stylus_y") != 191
                                or msg.get("action_kind") != "hissatsu"
                                or not isinstance(msg.get("state_hash"), int)
                            ):
                                raise AssertionError(f"unexpected match_frame: {msg}")
                            self.events["match_frame"] = True
                            _ws_send_json(conn, {
                                "type": "match_frame_ack",
                                "match_id": "match-live-loopback",
                                "seq": 1,
                                "server_seq": 1,
                                "tick": 60,
                            })
                            _ws_send_json(conn, {
                                "type": "match_frame_relayed",
                                "match_id": "match-live-loopback",
                                "from_character_id": "char-peer-2",
                                "side": "away",
                                "server_seq": 2,
                                "frame": {
                                    "match_id": "match-live-loopback",
                                    "seq": 1,
                                    "tick": 60,
                                    "input_bits": 1,
                                    "stylus_x": 100,
                                    "stylus_y": 80,
                                    "action_kind": "input",
                                    "state_hash": msg["state_hash"],
                                },
                            })
                        elif mtype == "match_goal_event":
                            if (
                                msg.get("match_id") != "match-live-loopback"
                                or msg.get("tick") != 120
                                or msg.get("scorer_side") != "home"
                            ):
                                raise AssertionError(f"unexpected match_goal_event: {msg}")
                            self.events["match_goal"] = True
                            _ws_send_json(conn, {
                                "type": "match_score_updated",
                                "match_id": "match-live-loopback",
                                "tick": 120,
                                "score_home": 1,
                                "score_away": 0,
                                "scorer_side": "home",
                            })
                        elif mtype == "match_phase_event":
                            if (
                                msg.get("match_id") != "match-live-loopback"
                                or msg.get("tick") != 180
                                or msg.get("next_phase") != "finished"
                            ):
                                raise AssertionError(f"unexpected match_phase_event: {msg}")
                            self.events["match_phase"] = True
                            _ws_send_json(conn, {
                                "type": "match_phase_changed",
                                "match_id": "match-live-loopback",
                                "tick": 180,
                                "phase": "finished",
                            })
                            _ws_send_json(conn, {
                                "type": "match_completed",
                                "match_id": "match-live-loopback",
                                "status": "completed",
                                "elo_delta": 16,
                                "new_elo": 1016,
                            })
                        else:
                            raise AssertionError(f"unexpected client message: {msg}")
                    else:
                        raise AssertionError(f"unexpected WS opcode: {op}")
        except Exception as exc:
            self.error = f"{type(exc).__name__}: {exc}"


class OnlineBridgeTest(unittest.TestCase):
    _tmpdir: tempfile.TemporaryDirectory | None = None
    _exe: Path | None = None

    @staticmethod
    def _compile(compiler: str, out_exe: Path, extra_flags: list[str] | None = None) -> None:
        cmd = [
            compiler,
            "-std=c++20",
            "-O1",
            "-Wall",
            "-Wextra",
            "-Werror",
            *(extra_flags or []),
            "-DNTR_ENGINE_VERSION=\"0.1.62-test\"",
            "-I", str(ROOT / "runtime" / "include"),
            str(ROOT / "runtime" / "src" / "online_bridge.cpp"),
            str(ROOT / "tools" / "tests" / "cpp" / "online_bridge_test.cpp"),
        ]
        if os.name == "nt":
            cmd.extend(["-lws2_32", "-lbcrypt"])
        else:
            cmd.append("-pthread")
        cmd.extend(["-o", str(out_exe)])
        build = subprocess.run(cmd, capture_output=True, text=True)
        if build.returncode != 0:
            raise RuntimeError(f"Failed to compile online_bridge_test:\n{build.stderr}")

    @classmethod
    def setUpClass(cls) -> None:
        compiler = _compiler()
        if not compiler:
            return
        cls._tmpdir = tempfile.TemporaryDirectory()
        cls._exe = Path(cls._tmpdir.name) / ("online_bridge_test.exe" if os.name == "nt" else "online_bridge_test")
        cls._compile(compiler, cls._exe)

    @classmethod
    def tearDownClass(cls) -> None:
        if cls._tmpdir is not None:
            cls._tmpdir.cleanup()

    def _run_live(self, exe: Path, env: dict[str, str] | None = None) -> None:
        secret_ticket = "iet_live_test_ticket_98765"
        server = _LoopbackIeProtocolServer(secret_ticket)
        server.start()
        try:
            url = f"ws://127.0.0.1:{server.port}/v1/online/ws"
            run = subprocess.run(
                [str(exe), "--live", url, secret_ticket],
                env=env,
                capture_output=True,
                text=True,
                timeout=30,
            )
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("live ok", run.stdout)
        finally:
            server.join(timeout=10.0)

        self.assertIsNone(server.error, f"loopback server error: {server.error}")
        for step, done in server.events.items():
            self.assertTrue(done, f"loopback server did not observe step: {step}")

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_unit_suite(self) -> None:
        assert self._exe is not None
        run = subprocess.run([str(self._exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ok", run.stdout)

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_live_loopback_websocket_integration(self) -> None:
        assert self._exe is not None
        self._run_live(self._exe)

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_suite_asan_ubsan(self) -> None:
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "online_bridge_test_asan"
            self._compile(compiler, exe, ["-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"])
            env = dict(os.environ)
            env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
            env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=90)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)
            self._run_live(exe, env=env)

    def test_log_hygiene_static_scan(self) -> None:
        src = (ROOT / "runtime" / "src" / "online_bridge.cpp").read_text(encoding="utf-8")
        log_calls = re.findall(r"NTR_LOG\s*\(([^;]*?)\)\s*;", src, flags=re.DOTALL)
        self.assertGreater(len(log_calls), 0, "expected NTR_LOG calls in online_bridge.cpp")
        forbidden = ("missing", "not found", "error", "failed")
        for call in log_calls:
            low = call.lower()
            for word in forbidden:
                self.assertNotIn(word, low, f"forbidden RecompLauncher trigger word {word!r} in NTR_LOG({call})")
            self.assertNotIn("ticket", low, f"secret ticket must never appear in NTR_LOG({call})")


if __name__ == "__main__":
    unittest.main()
