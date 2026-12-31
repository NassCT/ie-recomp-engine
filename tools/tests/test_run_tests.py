"""The parts of the suite CI runs side by side: every test file in one part, and only one."""
import unittest
from pathlib import Path

from run_tests import SLOW, files_of

TESTS = Path(__file__).resolve().parent
WORKFLOW = TESTS.parents[1] / ".github" / "workflows" / "tests.yml"


class PartsTest(unittest.TestCase):
    def test_every_file_is_in_exactly_one_part(self):
        names = sorted(p.stem for p in TESTS.glob("test*.py"))
        for parts in (1, 2, 3):
            shared = [name for part in range(1, parts + 1) for name in files_of(part, parts)]
            self.assertEqual(sorted(shared), names)
        self.assertLessEqual(set(SLOW), set(names))

    def test_ci_runs_all_the_parts(self):
        text = WORKFLOW.read_text(encoding="utf-8")
        for part in ("1/2", "2/2"):
            self.assertEqual(text.count(f'part: "{part}"'), 2)  # Linux, Windows


if __name__ == "__main__":
    unittest.main()
