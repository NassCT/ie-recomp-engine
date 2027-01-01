"""tools/ready_engine.py: the engine compiled in the Windows kit, with a compiler that only copies."""
import hashlib
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ready_engine  # noqa: E402

# -E writes the source and the game's header name when the source asks for it; -c an object with a date.
COMPILER = """#!/usr/bin/env python3
import sys, time
a = sys.argv
text = open([x for x in a if x.endswith(".cpp") and not x.startswith("-")][0]).read()
if "GAME" in text:
    text += [x for x in a if x.startswith("-DNTR_GAME_ID")][0]
out = a[a.index("-o") + 1]
if "-E" in a:
    open(out, "w").write(text)
else:
    open(out, "wb").write(b"\\x64\\x86\\x01\\x00" + int(time.time_ns() % 2**32).to_bytes(4, "little") + text.encode())
"""


class ReadyEngineTest(unittest.TestCase):
    def kit(self, top: Path) -> Path:
        for folder in ready_engine.READ:
            (top / folder).mkdir(parents=True)
            (top / folder / "a.h").write_text(folder)
        return top

    def test_digest_is_the_launcher_s(self):
        # The same kit and the same name as in the launcher's ready_engine.rs.
        with tempfile.TemporaryDirectory() as tmp:
            self.assertEqual(ready_engine.digest(self.kit(Path(tmp))),
                             "a30ebfeb323a50c24f9469036b2f2150358b2a108aff1fde73ce5859e5f0f35b")

    @unittest.skipIf(os.name == "nt", "the compiler here is a script")
    def test_objects(self):
        with tempfile.TemporaryDirectory() as tmp:
            kit = self.kit(Path(tmp) / "kit")
            (kit / "toolchain.txt").write_text("url=x\nsha256=" + "a" * 64 + "\n")
            (kit / "version.txt").write_text("1.2.3\n")
            (kit / "runtime" / "shared.cpp").write_text("shared")
            (kit / "runtime" / "own.cpp").write_text("GAME")
            (kit / "runtime" / "dated.cpp").write_text("__TIME__")
            (kit / "game" / "main.cpp").write_text("main")
            cxx = Path(tmp) / "cxx"
            cxx.write_text(COMPILER)
            cxx.chmod(0o755)
            # Two games: one object each for own.cpp, one for both of the others.
            self.assertEqual(ready_engine.make(kit, ["ie1", "ie2fr"], cxx), 4)
            lines = (kit / "engine" / "index.txt").read_text().splitlines()
            self.assertEqual(lines[:3], ["ie-engine 1", "toolchain " + "a" * 64, "sources " + ready_engine.digest(kit)])
            rows = {tuple(line.split()[:2]): line.split()[2:] for line in lines[3:]}
            self.assertEqual(sorted(rows), [(g, s) for g in ("ie1", "ie2fr")
                                            for s in ("game/main.cpp", "runtime/own.cpp", "runtime/shared.cpp")])
            self.assertEqual(rows["ie1", "runtime/shared.cpp"][1], rows["ie2fr", "runtime/shared.cpp"][1])
            self.assertNotEqual(rows["ie1", "runtime/own.cpp"][1], rows["ie2fr", "runtime/own.cpp"][1])
            for command, name in rows.values():
                made = (kit / "engine" / f"{name}.o").read_bytes()
                self.assertEqual(hashlib.sha256(made).hexdigest(), name)
                self.assertEqual(made[4:8], bytes(4))
            args = ready_engine.arguments("ie1", "1.2.3", "runtime/own.cpp")
            self.assertEqual(rows["ie1", "runtime/own.cpp"][0], ready_engine.command_id(args))
            self.assertEqual(args[-2:], ["-c", "{kit}/runtime/own.cpp"])


if __name__ == "__main__":
    unittest.main()
