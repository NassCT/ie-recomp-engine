"""How the game's sound reaches the audio device (runtime/src/audio_pacer.h, roadmap 1.6.b).

tools/tests/cpp/audio_pacer_test.cpp feeds the pacer one frame of sound per emulated frame and
plays it on a simulated device whose clock runs up to 0.3 % faster or slower than the frame
pacing, taking its samples in blocks of 8 to 31 ms, with frames up to 4 ms late. Over ten
minutes: no dropped frame, no silence and no starved device, the queue stays near its target
(50 ms) and the playback rate moves by 0.5 % at most. Also fast forward (the queue stays at the
target, and so does the latency after it), a 200 ms stall (one refill with silence) and late
frames caught up (nothing dropped). The old code dropped a frame each time the queue passed
167 ms, so latency crept up to that and then clicked. Also the game locked to a 60 Hz display
(frames 0.29 % faster, AudioPacer::set_speed: nothing changes) and a gap made on purpose (a
savestate loaded, a rewind let go: restart() refills without raising the target, roadmap 1.7.c).
Short cuts heard on Windows (1.7.c): a frame 40 ms late no longer runs the device dry (the
queue starts at 67 ms), one 60 ms late does at most twice in ten minutes (the target grows by
what was missing and a frame: a frame at a time took three cuts), a device that takes 40 ms
blocks never runs out with the target fitted to it, and where the sound stops it fades out
from its last samples (audio_tail, AudioHistory) instead of a hard cut.
A few seconds; needs a C++20 compiler.
"""
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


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
            capture_output=True, text=True)
        if build.returncode != 0:
            return False
        run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        return run.returncode == 0


@unittest.skipUnless(_compiler(), "no C++ compiler")
class AudioPacerTest(unittest.TestCase):
    def _build_and_run(self, extra_flags: list[str], label: str, test: str = "audio_pacer_test") -> None:
        compiler = _compiler()
        assert compiler is not None
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / (f"{test}_{label}.exe" if os.name == "nt" else f"{test}_{label}")
            opt = "-O1" if extra_flags else "-O2"
            build = subprocess.run(
                [compiler, "-std=c++20", opt, "-g", "-Wall", "-Wextra", "-Werror", *extra_flags,
                 "-I", ROOT / "runtime" / "src",
                 ROOT / "tools" / "tests" / "cpp" / f"{test}.cpp", "-o", exe],
                capture_output=True, text=True)
            self.assertEqual(build.returncode, 0, f"build ({label}) failed:\n{build.stderr}")
            env = dict(os.environ)
            if any("fsanitize" in f for f in extra_flags):
                env["ASAN_OPTIONS"] = "detect_leaks=0:halt_on_error=1:abort_on_error=1"
                env["UBSAN_OPTIONS"] = "print_stacktrace=1:halt_on_error=1"
            run = subprocess.run([exe], env=env, capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, f"run ({label}) failed:\n{run.stdout}{run.stderr}")
            self.assertIn("ok", run.stdout)

    def test_pacer(self):
        self._build_and_run([], "std")

    def test_slow_machine(self):
        self._build_and_run([], "std", "sound_stretch_test")

    def test_pacer_asan_ubsan(self):
        compiler = _compiler()
        assert compiler is not None
        if not _supports_asan_ubsan(compiler):
            if os.environ.get("NTR_REQUIRE_ASAN") == "1":
                self.fail("ASan/UBSan runtime required (NTR_REQUIRE_ASAN=1) but unavailable")
            self.skipTest("ASan/UBSan runtime unavailable on this toolchain")
        for test in ("audio_pacer_test", "sound_stretch_test"):
            self._build_and_run(["-fsanitize=address,undefined", "-fno-omit-frame-pointer"], "asan_ubsan", test)

    def test_host_audio_pacer_wiring(self):
        """host.cpp handles Decision::fade_tail, sample-aligned pause fade, silence immunity, and deferred resume."""
        host = (ROOT / "runtime" / "src" / "host.cpp").read_text(encoding="utf-8")

        m_tail = re.search(r"void play_audio_tail\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m_tail)
        self.assertIn("g_sound.history.push(tail, kTailSamples);", m_tail.group(0))

        m_fade = re.search(r"void fade_out_audio_queue\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m_fade)
        self.assertIn("if (!g_sound.silenced)", m_fade.group(0))
        self.assertIn("prepare_pause_fade(", m_fade.group(0))
        self.assertIn("g_sound.silenced = true;", m_fade.group(0))

        m_start = re.search(r"void start_audio\(\) \{.*?\n\}", host, re.S)
        self.assertIsNotNone(m_start)
        self.assertNotIn("SDL_ResumeAudioStreamDevice(", m_start.group(0))
        self.assertIn("g_sound.device_resumed = false;", m_start.group(0))

        m_push = re.search(r"void host_audio_push\(.*?\n\}", host, re.S)
        self.assertIsNotNone(m_push)
        push_body = m_push.group(0)
        self.assertIn("is_silent_frames(", push_body)
        self.assertIn("else if (d.fade_tail)", push_body)
        self.assertIn("play_audio_tail(g_sound.stream);", push_body)
        self.assertIn("g_sound.silenced = false;", push_body)
        self.assertIn("SDL_ResumeAudioStreamDevice(g_sound.stream);", push_body)


if __name__ == "__main__":
    unittest.main()
