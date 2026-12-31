"""Unit, ASan/UBSan, log-hygiene, host wiring, and live loopback integration tests for IE1 online hooks (roadmap 5.2 & 5.3).

Compiles runtime/src/online_bridge.cpp + runtime/src/ie1_online_hooks.cpp with
tools/tests/cpp/ie1_online_hooks_test.cpp (C++20, -Wall -Wextra -Werror) and verifies:
  1. Strict Solo dormancy (zero heap allocations, zero threads, zero sockets, zero HUD, zero logs).
  2. European IE1 cartridge scope (YEEF/YEEP/YEEI/YEES accepted; IE2 and YEEJ rejected cleanly).
  3. Version-aware verified ARM9 RAM address table (YEEF/YEEP -0x560/YEEI -0x200/YEES -0x120),
     live-verified CharacterManager/FieldEntity/EventScriptManager/SceneManager pointer chains,
     bounds checks, and cross-region map_code_to_id determinism.
  4. MoveThrottle 10 Hz rate cap, deadband suppression, dir/anim/busy updates, and immediate flush
     on map transition.
  5. sanitize_hud_text ANSI/OSC/Bidi/control stripping, Latin/German/Spanish folding, and length cap.
  6. OnlineSessionController Queued/Connected/PvP/Spec HUD states, under-16 chat guard, 6-language
     chat tags, notice TTL expiry, RemotePlayerTracker interpolation, bounds-checked ARM9 RAM
     60-tick checkpoint hashing, overworld move suppression during active PvP, and reconnect replay.
  7. Live loopback RFC 6455 WebSocket integration test verifying exact move throttling, deadband,
     map transition flush, cutscene suppression, sanitized chat toast, RTT badge, and clean Close.
  8. Full C++ unit + live suite under AddressSanitizer + UndefinedBehaviorSanitizer (enforced when
     NTR_REQUIRE_ASAN=1).
  9. Static RecompLauncher log hygiene and host.cpp Solo-dormant wiring guards.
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
# Deterministic FNV-1a map IDs from map_code_to_id() for live-verified IE1 maps:
MAP_ID_MR01B04 = 3621  # Raimon outdoor clubroom area ("mr01b04")
MAP_ID_MR01I11 = 787   # Raimon clubroom interior ("mr01i11")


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


class _LoopbackSessionServer:
    """RFC 6455 loopback server verifying OnlineSessionController overworld hook behavior."""

    def __init__(self, expected_ticket: str) -> None:
        self.expected_ticket = expected_ticket
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.sock.bind(("127.0.0.1", 0))
        self.sock.listen(1)
        self.sock.settimeout(10.0)
        self.port = self.sock.getsockname()[1]
        self.moves: list[dict] = []
        self.events: dict[str, bool] = {
            "handshake": False,
            "hello": False,
            "chat": False,
            "ping": False,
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

                # Expect ClientHello first.
                op, payload = _ws_read_client_frame(conn)
                if op != 0x1:
                    raise AssertionError(f"expected Text frame for Hello, got {op}")
                hello = json.loads(payload.decode("utf-8"))
                if hello.get("type") != "hello" or hello.get("ticket") != self.expected_ticket:
                    raise AssertionError(f"unexpected hello: {hello}")
                self.events["hello"] = True

                # Send Welcome + mr01b04 PresenceSnapshot.
                _ws_send_json(conn, {
                    "type": "welcome",
                    "character_id": "char-live-1",
                    "name": "Mark",
                    "cartridge": "YEEF",
                    "map_id": MAP_ID_MR01B04,
                    "channel_id": 1,
                    "online_players": 2,
                    "max_players": 200,
                    "chat_restricted_by_age": False,
                })
                _ws_send_json(conn, {
                    "type": "presence_snapshot",
                    "map_id": MAP_ID_MR01B04,
                    "channel_id": 1,
                    "players": [{
                        "character_id": "char-peer-2",
                        "name": "Axel",
                        "cartridge": "YEEP",
                        "map_id": MAP_ID_MR01B04,
                        "channel_id": 1,
                        "x": 5.0,
                        "y": 0.0,
                        "z": 2.0,
                        "dir": 1,
                        "anim": 0,
                        "busy": False,
                    }],
                })

                while True:
                    op, payload = _ws_read_client_frame(conn)
                    if op == 0x8:
                        if len(payload) >= 2:
                            code = struct.unpack("!H", payload[:2])[0]
                            if code != 1000:
                                raise AssertionError(f"expected close code 1000, got {code}")
                        self.events["close"] = True
                        break
                    if op == 0xA:
                        continue
                    if op != 0x1:
                        raise AssertionError(f"unexpected opcode {op}")

                    msg = json.loads(payload.decode("utf-8"))
                    mtype = msg.get("type")
                    if mtype == "move":
                        self.moves.append(msg)
                        if len(self.moves) == 2:
                            # Reply to move #2 with remote peer movement update.
                            _ws_send_json(conn, {
                                "type": "player_moved",
                                "character_id": "char-peer-2",
                                "name": "Axel",
                                "cartridge": "YEEP",
                                "map_id": MAP_ID_MR01B04,
                                "channel_id": 1,
                                "x": 15.0,
                                "y": 0.0,
                                "z": 2.0,
                                "dir": 3,
                                "anim": 1,
                                "busy": False,
                            })
                        elif msg.get("map_id") == MAP_ID_MR01I11:
                            # Reply to clubroom transition with mr01i11 PresenceSnapshot (YEEI peer).
                            _ws_send_json(conn, {
                                "type": "presence_snapshot",
                                "map_id": MAP_ID_MR01I11,
                                "channel_id": 1,
                                "players": [{
                                    "character_id": "char-peer-3",
                                    "name": "Jude",
                                    "cartridge": "YEEI",
                                    "map_id": MAP_ID_MR01I11,
                                    "channel_id": 1,
                                    "x": 8.0,
                                    "y": 0.0,
                                    "z": 1.0,
                                    "dir": 0,
                                    "anim": 0,
                                    "busy": False,
                                }],
                            })
                    elif mtype == "chat":
                        self.events["chat"] = True
                        # Reply with ANSI escapes + French accents to test HUD sanitization live.
                        _ws_send_json(conn, {
                            "type": "chat_message",
                            "id": "msg-1",
                            "channel": msg["channel"],
                            "from_character_id": "char-live-1",
                            "from_name": "Mark",
                            "text": "\x1b[33mSalut Équipe!\x1b[0m",
                            "sent_at_ms": 1765850000123,
                        })
                    elif mtype == "ping":
                        if msg.get("seq") != 42:
                            raise AssertionError(f"unexpected ping seq: {msg}")
                        self.events["ping"] = True
                        _ws_send_json(conn, {
                            "type": "pong",
                            "seq": 42,
                            "server_time_ms": 1765850000456,
                        })
                    else:
                        raise AssertionError(f"unexpected client message: {msg}")
        except Exception as exc:
            self.error = f"{type(exc).__name__}: {exc}"


class Ie1OnlineHooksTest(unittest.TestCase):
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
            str(ROOT / "runtime" / "src" / "ie1_online_hooks.cpp"),
            str(ROOT / "runtime" / "src" / "ie2_online_hooks.cpp"),
            str(ROOT / "runtime" / "src" / "online_start_state.cpp"),
            str(ROOT / "runtime" / "src" / "ie1_sprite_sheet.cpp"),
            str(ROOT / "tools" / "tests" / "cpp" / "ie1_online_hooks_test.cpp"),
        ]
        if os.name == "nt":
            cmd.extend(["-lws2_32", "-lbcrypt"])
        else:
            cmd.append("-pthread")
        cmd.extend(["-o", str(out_exe)])
        build = subprocess.run(cmd, capture_output=True, text=True)
        if build.returncode != 0:
            raise RuntimeError(f"Failed to compile ie1_online_hooks_test:\n{build.stderr}")

    @classmethod
    def setUpClass(cls) -> None:
        compiler = _compiler()
        if not compiler:
            return
        cls._tmpdir = tempfile.TemporaryDirectory()
        cls._exe = Path(cls._tmpdir.name) / (
            "ie1_online_hooks_test.exe" if os.name == "nt" else "ie1_online_hooks_test"
        )
        cls._compile(compiler, cls._exe)

    @classmethod
    def tearDownClass(cls) -> None:
        if cls._tmpdir is not None:
            cls._tmpdir.cleanup()

    def _run_live(self, exe: Path, env: dict[str, str] | None = None) -> None:
        secret_ticket = "iet_live_hooks_ticket_54321"
        server = _LoopbackSessionServer(secret_ticket)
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

        # Exactly 3 moves expected on the wire (from real default YEEF pointer-chain addresses):
        #   #1 initial mr01b04 (10.0, 0.0, 4.0), dir=2 (E), anim=1 (walk), busy=False
        #   #2 real move on mr01b04 (12.5, 0.0, -3.25), dir=4 (S), anim=2 (run) [jitter & 40 ms burst suppressed]
        #   #3 immediate mr01i11 clubroom transition (2.0, 0.0, 1.0), busy=True [cutscene mr01b51 suppressed]
        self.assertEqual(len(server.moves), 3, f"expected 3 throttled moves, got {server.moves}")
        self.assertEqual(server.moves[0]["map_id"], MAP_ID_MR01B04)
        self.assertAlmostEqual(server.moves[0]["x"], 10.0, places=3)
        self.assertEqual(server.moves[0]["dir"], 2)
        self.assertEqual(server.moves[0]["anim"], 1)
        self.assertFalse(server.moves[0]["busy"])
        self.assertEqual(server.moves[1]["map_id"], MAP_ID_MR01B04)
        self.assertAlmostEqual(server.moves[1]["x"], 12.5, places=3)
        self.assertAlmostEqual(server.moves[1]["z"], -3.25, places=3)
        self.assertEqual(server.moves[1]["dir"], 4)
        self.assertEqual(server.moves[1]["anim"], 2)
        self.assertEqual(server.moves[2]["map_id"], MAP_ID_MR01I11)
        self.assertAlmostEqual(server.moves[2]["x"], 2.0, places=3)
        self.assertTrue(server.moves[2]["busy"])

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_cpp_unit_suite(self) -> None:
        assert self._exe is not None
        run = subprocess.run([str(self._exe)], capture_output=True, text=True, timeout=60)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
        self.assertIn("ok", run.stdout)

    @unittest.skipUnless(_compiler(), "no C++ compiler")
    def test_live_loopback_session_integration(self) -> None:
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
            exe = Path(tmp) / "ie1_online_hooks_test_asan"
            self._compile(compiler, exe, ["-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer"])
            env = dict(os.environ)
            env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
            env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([str(exe)], env=env, capture_output=True, text=True, timeout=90)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("ok", run.stdout)
            self._run_live(exe, env=env)

    def test_log_hygiene_static_scan(self) -> None:
        src = (ROOT / "runtime" / "src" / "ie1_online_hooks.cpp").read_text(encoding="utf-8")
        log_calls = re.findall(r"NTR_LOG\s*\(([^;]*?)\)\s*;", src, flags=re.DOTALL)
        self.assertGreater(len(log_calls), 0, "expected NTR_LOG calls in ie1_online_hooks.cpp")
        forbidden = ("missing", "not found", "error", "failed")
        for call in log_calls:
            low = call.lower()
            for word in forbidden:
                self.assertNotIn(
                    word, low, f"forbidden RecompLauncher trigger word {word!r} in NTR_LOG({call})"
                )
            self.assertNotIn("ticket", low, f"secret ticket must never appear in NTR_LOG({call})")

    def test_host_solo_wiring_static_guards(self) -> None:
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        self.assertIn("#include <ntr/ie1_online_hooks.h>", host_src)
        self.assertIn("online::OnlineSessionController g_online;", host_src)
        self.assertIn("start_online_if_enabled();", host_src)
        self.assertIn("tick_online();", host_src)
        self.assertIn("draw_online_hud();", host_src)
        self.assertIn("g_online.stop();", host_src)
        # Verify strict single-branch Solo dormancy guard in both tick_online and draw_online_hud.
        tick_fn = re.search(r"void tick_online\(\)\s*\{([^}]+)\}", host_src)
        self.assertIsNotNone(tick_fn, "tick_online() helper must exist in host.cpp")
        assert tick_fn is not None
        self.assertTrue(
            tick_fn.group(1).lstrip().startswith("if (!g_online.is_active()) return;"),
            "tick_online() must immediately return when g_online is inactive",
        )
        hud_fn = re.search(r"void draw_online_hud\(\)\s*\{(.*?)SDL_SetRenderScale", host_src, flags=re.DOTALL)
        self.assertIsNotNone(hud_fn, "draw_online_hud() helper must exist in host.cpp")
        assert hud_fn is not None
        self.assertTrue(
            hud_fn.group(1).lstrip().startswith("if (!g_online.is_active()) return;"),
            "draw_online_hud() must immediately return when g_online is inactive",
        )

    def test_remote_sprites_solo_guard(self) -> None:
        # Remote players join the 3D frame through a gpu3d swap hook: installed only for an online
        # session or the development ghost test, never in Solo mode.
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        start_fn = re.search(r"void start_online_if_enabled\(\)\s*\{(.*?)\n\}", host_src, flags=re.DOTALL)
        self.assertIsNotNone(start_fn)
        assert start_fn is not None
        body = start_fn.group(1)
        self.assertIn("const bool online = g_online.start_from_env(", body)
        self.assertIn("if (online || ghost_test_mode()) gpu3d_set_swap_hook(remote_players_swap_hook);", body)
        self.assertEqual(host_src.count("gpu3d_set_swap_hook("), 1)
        gpu_src = (ROOT / "runtime" / "src" / "gpu3d.cpp").read_text(encoding="utf-8")
        self.assertIn("if (g_swap_hook && !gx.building.empty()) g_swap_hook();", gpu_src)


    def test_host_online_fair_play_static_guards(self) -> None:
        """Online (roadmap 5.2): the server has the last word, so fast forward, rewind,
        savestates, auto A, NTR_POKE and Restart are off; Solo keeps every one of them."""
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        ui_src = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        self.assertIn("bool online_rules() { return g_online.is_active(); }", host_src)

        def body(signature: str) -> str:
            m = re.search(re.escape(signature) + r"\s*\{(.*?)\n\}", host_src, flags=re.DOTALL)
            self.assertIsNotNone(m, f"{signature} must exist in host.cpp")
            assert m is not None
            return m.group(1)

        self.assertTrue(body("bool fast_forward()").lstrip().startswith("if (online_rules()) return false;"))
        self.assertIn("!online_rules() && (g_in.turbo_held || g_in.turbo_latched)", host_src)
        self.assertTrue(body("void apply_pokes()").lstrip().startswith("if (online_rules()) return;"))
        self.assertIn("if (online_rules()) {", body("void rewind_tick()"))
        refresh = body("void refresh_input()")
        for lock in ("FastForward", "AutoA", "Rewind", "Savestates"):
            self.assertIn(f"fair_play_blocked(online::FairPlayLock::{lock})", refresh)
        self.assertIn("if (just(kBindSaveState) && !online) savestate_request_save(g_in.slot);", refresh)
        self.assertIn("if (just(kBindLoadState) && !online) savestate_request_load(g_in.slot);", refresh)
        # Solo: the toggles still latch as before.
        self.assertIn("if (just(kBindFastForwardToggle)) g_in.ff_latched = !g_in.ff_latched;", refresh)
        self.assertIn("if (just(kBindTurboToggle)) g_in.turbo_latched = !g_in.turbo_latched;", refresh)
        menu = body("bool open_menu(bool over_pause = false)")
        self.assertTrue(menu.lstrip().startswith("if (online_rules()) {  // online there is no pause menu"))
        self.assertIn("opts.online = online_rules();", body("ui::SettingsOptions menu_options()"))
        self.assertIn("if (online_rules()) break;  // not in the online menu (fair play)", menu)
        self.assertIn("fair_play_blocked(online::FairPlayLock::Restart);", menu)
        present = body("void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,\n                  int bottom_margin)")
        self.assertIn("if (!online_rules()) {  // online: no savestate (NTR_STATE_SAVE / _LOAD)", present)
        self.assertIn('if (const std::string saved = online_rules() ? "" : savestate_describe(kSuspendSlot); !saved.empty()) {', present)
        # The translated badge and window title; the ASCII status pill only in diagnostic mode.
        self.assertIn('ui::online_badge(L("ONLINE")', host_src)
        self.assertIn('(online_rules() ? L(" \u2014 Online") : "")', host_src)
        self.assertIn("if (!host_verbose_logs()) return;", body("void draw_online_hud()"))
        # The touch fast forward button is not drawn online and does nothing.
        self.assertIn("if ((b.control == touch::kFastForward || b.control == touch::kRewind || b.control == touch::kTurbo) && online_rules()) continue;", host_src)
        self.assertIn("if (!online_rules()) {\n        if (g_touch.pad.held(touch::kFastForward))", host_src)
        # Pause menu online: a slimmer menu, the blocked things are not shown at all (not greyed).
        self.assertIn('if (!options.online) entries.push_back({Page::States, 0, L("Quick saves"), "save", L("GAME")});', ui_src)
        self.assertIn('if (!options.online) entries.push_back({Page::Mods, 0, L("Mods"), "mods"});', ui_src)
        self.assertIn("if (options.online) {  // fair play: no Restart online, Quit alone", ui_src)
        self.assertIn("if (!options.online && ask_dialog(\"##restart_q\"", ui_src)
        self.assertIn("if (g_session.options.online && online_hidden_shortcut(actions[i].key)) continue;", ui_src)
        self.assertIn("if (solo) speed_rows();", ui_src)
        hidden = re.search(r"bool online_hidden_shortcut\(const char\* key\) \{(.*?)\n\}", ui_src, flags=re.DOTALL)
        self.assertIsNotNone(hidden)
        assert hidden is not None
        for key in ("fast_forward", "fast_forward_toggle", "turbo", "turbo_toggle", "rewind", "save_state",
                    "load_state", "state_slot_prev", "state_slot_next", "pause"):
            self.assertIn(f'"{key}"', hidden.group(1))
        for kept in ("menu", "screenshot", "fullscreen", "swap_screens", "debug_dump"):
            self.assertNotIn(f'"{kept}"', hidden.group(1))
        self.assertNotIn("BeginDisabled(restart_off)", ui_src)
        self.assertNotIn("online_states_off", ui_src)

    def test_online_boot_static_guards(self) -> None:
        """Online start (docs/online/IE1-ONLINE-BOOT.md): straight into the world only for an
        online session (or NTR_ONLINE_BOOT_TEST) of a European IE1 cartridge; a reset parameter
        the game left for itself is kept; no button is ever pressed for the player; START is
        filtered online only. Solo is untouched (no hook at all)."""
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        boot_src = (ROOT / "runtime" / "src" / "boot.cpp").read_text(encoding="utf-8")

        def body(src: str, signature: str) -> str:
            m = re.search(re.escape(signature) + r"\s*\{(.*?)\n\}", src, flags=re.DOTALL)
            self.assertIsNotNone(m, f"{signature} must exist")
            assert m is not None
            return m.group(1)

        param = body(host_src, "uint32_t host_boot_reset_parameter()")
        self.assertIn("if (!host_online_start(cart) || !online_start_ready()) return 0;", param)
        # A European IE1 cartridge, or a French IE2 one behind NTR_ONLINE_IE2=1 (is_online_cartridge).
        self.assertIn("return host_online_session() && online::is_online_cartridge(game_version().game_code, cart);",
                      body(host_src, "bool host_online_start(online::Cartridge& cart)"))
        start_src = (ROOT / "runtime" / "src" / "online_start.cpp").read_text(encoding="utf-8")
        install = body(start_src, "void online_start_install_hooks()")
        self.assertLess(install.index("!host_online_start(cart)) return;"), install.index("hook("))
        # A bad save stops before the game runs (its own start would write a new header over it).
        self.assertLess(boot_src.index("host_online_check_save();"), boot_src.index("fiber_create(arm9_main"))
        self.assertLess(param.index("return 0;"), param.index("g_boot.on = true;"))
        self.assertIn("return online::kIe1OnlineBootResetParameter;", param)
        held = body(host_src, "uint16_t player_buttons()")  # the player's; native mods come after (Solo only)
        self.assertIn("if (!g_boot.on) return held;", held)
        self.assertLess(held.index("if (!g_boot.on) return held;"), held.index("card_inputs.buttons(card_over_game(), held)"))
        self.assertIn("online::ie1_online_filter_buttons(fresh, g_boot.app, g_boot.overworld)", held)
        self.assertIn("return g_boot.on ? g_boot.card_inputs.pen(card_over_game(), down) : down;", body(host_src, "bool player_pen()"))
        tick = body(host_src, "void tick_online_boot()")
        self.assertTrue(tick.lstrip().startswith("if (!g_boot.on) return;"))
        self.assertNotIn("wr8(", tick)
        self.assertIn("tick_online_boot();", body(host_src, "void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,\n                  int bottom_margin)"))
        self.assertIn('getenv("NTR_ONLINE_BOOT_TEST")', host_src)
        self.assertIn("const bool draw_loading = card_over_game();", host_src)
        # The online start never speeds the game up (fair play).
        self.assertNotIn("g_boot", body(host_src, "bool fast_forward()"))
        # boot.cpp: the launcher's or the game's own reset parameter first, the online one otherwise.
        self.assertIn("const uint32_t online = host_boot_reset_parameter();", boot_src)
        self.assertLess(boot_src.index('getenv("NTR_RESET_PARAMETER")'), boot_src.index("} else if (online) {"))

    def test_online_autosave_static_guards(self) -> None:
        """Automatic online save (docs/online/IE1-ONLINE-SAVE.md): only with the online start
        (g_boot.on: an online session or NTR_ONLINE_BOOT_TEST of a European IE1 cartridge); the
        game's own routine called from the Task_RunAll hook, never while its save buffer is out;
        Quit and the window's close wait for the save; Solo never installs the hook."""
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        task_src = (ROOT / "runtime" / "src" / "task.cpp").read_text(encoding="utf-8")

        def body(src: str, signature: str) -> str:
            m = re.search(re.escape(signature) + r"\s*\{(.*?)\n\}", src, flags=re.DOTALL)
            self.assertIsNotNone(m, f"{signature} must exist")
            assert m is not None
            return m.group(1)

        # The hook is installed only by the online start, after its own checks.
        # The station's train (docs/features/STATION.md) has the other, in Solo: never in an online session.
        self.assertEqual(host_src.count("set_task_frame_hook("), 2)
        # The offline tournament (NTR_TOURNAMENT) shares it, with the same rule.
        solo = body(host_src, "void start_tournament()")
        self.assertIn("if (tournament_ready() || station_on() || station_arrives()) set_task_frame_hook(solo_guest_hook);", solo)
        tournament_src = (ROOT / "runtime" / "src" / "tournament.cpp").read_text(encoding="utf-8")
        self.assertRegex(tournament_src, r"g\.ready = [^;]*!host_online_session\(\)")
        station_src = (ROOT / "runtime" / "src" / "station.cpp").read_text(encoding="utf-8")
        station = body(station_src, "void station_install_hooks()")
        self.assertLess(station.index("!on_the_line(cart)"), station.index("g.on = true;"))
        self.assertIn("return !host_online_session() &&", body(station_src, "bool on_the_line(online::Cartridge& cart)"))
        param = body(host_src, "uint32_t host_boot_reset_parameter()")
        self.assertIn("start_online_autosave(cart);", param)
        self.assertLess(param.index("host_online_start(cart)"), param.index("start_online_autosave(cart);"))
        start = body(host_src, "void start_online_autosave(online::Cartridge cart)")
        self.assertIn("set_task_frame_hook(autosave_guest_hook);", start)
        # Only a cartridge whose save routine is mapped (IE1 Europe, IE2 France: IE2-HOOKS.md).
        self.assertLess(start.index("if (!addrs.mapped())"), start.index("set_task_frame_hook(autosave_guest_hook);"))
        hook = body(host_src, "void autosave_guest_hook(Cpu& c)")
        self.assertTrue(hook.lstrip().startswith("if (!g_autosave.on) return;"))
        self.assertIn("rd32(mgr + online::kIe1SaveMgrBufferOffset) != 0", hook)
        self.assertLess(hook.index("kIe1SaveMgrBufferOffset"), hook.index("call_address(c, g_autosave.addrs.save_fn);"))
        self.assertIn("c.r[2] = 1;", hook)  # asynchronous, as the menu
        self.assertIn("call_address(c, g_autosave.addrs.poll_fn);", hook)
        # task.cpp: after every task's turn, the caller's registers given back.
        run_all = body(task_src, "void hle_task_run_all(Cpu& c, GuestFn)")
        self.assertLess(run_all.index("give_turn(c, index);"), run_all.index("g_frame_hook(c);"))
        self.assertIn("load_registers(c, saved);", run_all)
        # Once a frame, after the online start's state; the save signal also headless.
        present = body(host_src, "void host_present(const uint32_t* top, int top_scale, int top_margin, const uint32_t* bottom, int bottom_scale,\n                  int bottom_margin)")
        self.assertLess(present.index("tick_online_boot();"), present.index("tick_online_autosave();"))
        self.assertLess(present.index("tick_online_autosave();"), present.index("online_save_tick();"))
        self.assertTrue(body(host_src, "void tick_online_autosave()").lstrip().startswith("if (!g_autosave.on) return;"))
        # Quit, the window's close and NTR_EXIT_FRAME save first online; Solo quits at once.
        self.assertIn('quit_after_online_save("quit from the online menu");', host_src)
        self.assertIn('quit_after_online_save("closed the window");', body(host_src, "void handle_events()"))
        self.assertTrue(body(host_src, "void quit_after_online_save(const char* reason)").lstrip().startswith(
            "if (!g_autosave.on) quit(reason);"))
        # The automatic save's write is signalled as such, without the chat line.
        tick = body(host_src, "void online_save_tick()")
        self.assertIn("online_save_write_signal(online::OnlineSaveReason::AutoSaved);", tick)
        self.assertLess(tick.index("autosave_claims_write()"), tick.index("add_system_chat_line"))

    def test_online_interface_static_guards(self) -> None:
        """Online (the owner's PokeMMO model, 2026-12-21): the game never stops, the menu key opens
        the online menu over the running game, the blocked keys do nothing and show nothing, and
        the online shortcuts are there. Solo keeps the pause and the pause menu."""
        host_src = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")
        ui_src = (ROOT / "runtime" / "ui" / "ui.cpp").read_text(encoding="utf-8")
        cfg_src = (ROOT / "runtime" / "src" / "config.cpp").read_text(encoding="utf-8")

        def body(signature: str) -> str:
            m = re.search(re.escape(signature) + r"\s*\{(.*?)\n\}", host_src, flags=re.DOTALL)
            self.assertIsNotNone(m, f"{signature} must exist in host.cpp")
            assert m is not None
            return m.group(1)

        tail = body("void end_windowed_frame()")
        self.assertIn("if (online_rules()) {  // the game never stops online", tail)
        self.assertIn("online_open_panel(ui::OnlineTab::Players);", tail)
        self.assertNotIn("online_save_tick();", tail)  # once a frame in host_present (headless too)
        # Solo: the pause and the pause menu, in the other branch (once the frame for the Display page is kept).
        self.assertRegex(tail, r"\} else if \(\(g_in.want_pause \|\| g_in.want_menu\) && preview_ready\(\)\) \{\s*if \(g_in.want_pause\) run_pause\(\);\s*if \(g_in.want_menu\) open_menu\(\);\s*preview_end\(\);\s*\}")
        self.assertTrue(body("void run_pause()").lstrip().startswith("if (online_rules()) {  // the game never stops online"))
        refresh = body("void refresh_input()")
        self.assertTrue(refresh.lstrip().startswith("if (online_ui_captures()) {"))
        self.assertIn("if (just(kBindPause) && !online) g_in.want_pause = true;", refresh)
        self.assertIn("if (just(kBindOnlineChat)) online_open_chat();", refresh)
        self.assertIn("if (just(kBindOnlineFriends) && !online_open_duel()) online_open_panel(ui::OnlineTab::Friends);", refresh)
        self.assertIn("bool online_ui_captures() { return online_rules() && (g_onl.panel || g_onl.chat || g_onl.card); }", host_src)
        self.assertIn("if (!online_rules() && !(g_autosave.on && online_boot_test())) return;", body("void online_save_tick()"))
        self.assertIn("else if (online_ui_captures() && online_ui_event(ev)) {", body("void handle_events()"))
        # No "not available online" card any more: the blocked keys simply do nothing.
        self.assertNotIn("Not available online", host_src)
        self.assertNotIn("g_fair_play.shown(", host_src)
        self.assertIn('NTR_LOG("[online] fair play: %s is off while online\\n"', host_src)
        # The online shortcuts: bound by default, in the online menu's Controls page only.
        self.assertIn('"online_players", "online_chat", "online_friends", ', host_src)
        self.assertIn('if (just(kBindPhoto) && !online) photo_request();', host_src)
        for default in ("online_players = Tab\n", "online_chat = T\n", "online_friends = F\n",
                        "online_players = lefttrigger\n", "online_friends = righttrigger\n"):
            self.assertEqual(cfg_src.count(default), 2, default)
        self.assertIn("if (g_session.options.online) {\n        section(L(\"ONLINE\"));", ui_src)
        self.assertIn("if (can_share_input(g_pending.key.c_str(), actions[a].key)) continue;", ui_src)

    def test_no_notice_only_in_english(self) -> None:
        """A notice of ours goes through set_notice_text(L("...")), never set_notice("...")."""
        src = (ROOT / "runtime" / "src" / "ie1_online_hooks.cpp").read_text(encoding="utf-8")
        # "Notice: " is glued to the server's own text, which only exists in English.
        self.assertEqual(set(re.findall(r'set_notice\(\s*(?:std::string\()?"([^"]*)"', src)), {"Notice: "})

    def test_online_texts_translated(self) -> None:
        keys = [
            " \u2014 Online", "ONLINE", "Online", "Settings", "Players", "Friends", "Say something\u2026",
            "Online save", "Game saved: your progress goes to the server.", "Players here (hold)", "Chat",
            "Saved", "Automatic save: every %d min and when you quit",
        ]
        for lang in ("fr", "it", "ja", "es", "de"):
            entries = {}
            for line in (ROOT / "runtime" / "ui" / "lang" / f"{lang}.tsv").read_text(encoding="utf-8").splitlines():
                if line and not line.startswith("#") and "\t" in line:
                    en, tr = line.split("\t", 1)
                    entries[en] = tr
            for key in keys:
                self.assertTrue(entries.get(key), f"{lang}: {key!r} must be translated")
        fr = (ROOT / "runtime" / "ui" / "lang" / "fr.tsv").read_text(encoding="utf-8")
        self.assertIn("ONLINE\tEN LIGNE", fr)
        self.assertIn(" \u2014 Online\t \u2014 En ligne", fr)


if __name__ == "__main__":
    unittest.main()
