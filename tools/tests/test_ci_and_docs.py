"""Static checks for GitHub Actions workflows, Android anti-game-data validation, and DS engine docs."""
from __future__ import annotations

import base64
import re
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = ROOT / ".github" / "workflows"
DOCS_DIR = ROOT / "docs"

sys.path.insert(0, str(ROOT / "tools"))
from check_package import problems as check_package_problems  # noqa: E402

try:
    import yaml  # type: ignore[import-not-found]
except ImportError:
    yaml = None


# ---------------------------------------------------------------------------
# Pure-stdlib workflow parser (works on CI runners without PyYAML)

def _strip_comment(line: str) -> str:
    in_single = False
    in_double = False
    for idx, ch in enumerate(line):
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            in_double = not in_double
        elif ch == "#" and not in_single and not in_double:
            if idx == 0 or line[idx - 1].isspace():
                return line[:idx].rstrip()
    return line.rstrip()


def _unquote(val: str) -> str:
    v = val.strip()
    if len(v) >= 2 and v[0] == v[-1] and v[0] in ("'", '"'):
        return v[1:-1]
    return v


def _parse_block_scalar(lines: list[str], start: int, parent_indent: int, folded: bool) -> tuple[str, int]:
    collected: list[str] = []
    block_indent: int | None = None
    i = start
    while i < len(lines):
        raw = lines[i]
        stripped = raw.strip()
        if not stripped:
            collected.append("")
            i += 1
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if indent <= parent_indent:
            break
        if block_indent is None:
            block_indent = indent
        collected.append(raw[min(indent, block_indent):])
        i += 1
    while collected and collected[-1] == "":
        collected.pop()
    if folded:
        text = " ".join(part.strip() for part in collected if part.strip())
    else:
        text = "\n".join(collected)
    return text, i


def _parse_workflow_stdlib(text: str) -> dict:
    """Minimal GitHub Actions workflow extractor using only the Python stdlib."""
    lines = text.splitlines()
    data: dict = {
        "name": "",
        "on": {},
        "permissions": None,
        "env": {},
        "jobs": {},
    }
    i = 0
    n = len(lines)
    while i < n:
        raw = lines[i]
        clean = _strip_comment(raw)
        if not clean.strip():
            i += 1
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if indent != 0:
            i += 1
            continue
        key, _, rest = clean.partition(":")
        key = key.strip()
        val = rest.strip()

        if key == "name":
            data["name"] = _unquote(val)
            i += 1
        elif key == "permissions":
            if val == "{}":
                data["permissions"] = {}
                i += 1
            elif val:
                data["permissions"] = _unquote(val)
                i += 1
            else:
                perms: dict[str, str] = {}
                i += 1
                while i < n:
                    sub_raw = lines[i]
                    sub = _strip_comment(sub_raw)
                    if not sub.strip():
                        i += 1
                        continue
                    sub_indent = len(sub_raw) - len(sub_raw.lstrip(" "))
                    if sub_indent == 0:
                        break
                    pk, _, pv = sub.strip().partition(":")
                    perms[pk.strip()] = _unquote(pv)
                    i += 1
                data["permissions"] = perms
        elif key == "env":
            i += 1
            while i < n:
                sub_raw = lines[i]
                sub = _strip_comment(sub_raw)
                if not sub.strip():
                    i += 1
                    continue
                sub_indent = len(sub_raw) - len(sub_raw.lstrip(" "))
                if sub_indent == 0:
                    break
                ek, _, ev = sub.strip().partition(":")
                data["env"][ek.strip()] = _unquote(ev)
                i += 1
        elif key == "on":
            if val.startswith("[") and val.endswith("]"):
                for item in val[1:-1].split(","):
                    t = _unquote(item)
                    if t:
                        data["on"][t] = {}
                i += 1
            elif val:
                data["on"][_unquote(val)] = {}
                i += 1
            else:
                i += 1
                cur_trigger: str | None = None
                trigger_indent: int | None = None
                cur_input: str | None = None
                in_inputs = False
                inputs_indent: int | None = None
                while i < n:
                    sub_raw = lines[i]
                    sub = _strip_comment(sub_raw)
                    if not sub.strip():
                        i += 1
                        continue
                    sub_indent = len(sub_raw) - len(sub_raw.lstrip(" "))
                    if sub_indent == 0:
                        break
                    if trigger_indent is None or sub_indent <= trigger_indent:
                        trigger_indent = sub_indent
                        tk, _, tv = sub.strip().partition(":")
                        cur_trigger = tk.strip()
                        data["on"][cur_trigger] = {}
                        in_inputs = False
                        cur_input = None
                        inputs_indent = None
                    elif cur_trigger is not None:
                        tk, _, tv = sub.strip().partition(":")
                        tk = tk.strip()
                        tv = tv.strip()
                        if tk == "inputs" and not in_inputs:
                            in_inputs = True
                            inputs_indent = sub_indent
                            data["on"][cur_trigger]["inputs"] = {}
                        elif in_inputs and inputs_indent is not None:
                            if sub_indent <= inputs_indent:
                                in_inputs = False
                                cur_input = None
                            elif sub_indent == inputs_indent + 2:
                                cur_input = tk
                                data["on"][cur_trigger]["inputs"][cur_input] = {}
                            elif cur_input is not None:
                                data["on"][cur_trigger]["inputs"][cur_input][tk] = _unquote(tv)
                    i += 1
        elif key == "jobs":
            i += 1
            while i < n:
                j_raw = lines[i]
                j_clean = _strip_comment(j_raw)
                if not j_clean.strip():
                    i += 1
                    continue
                j_indent = len(j_raw) - len(j_raw.lstrip(" "))
                if j_indent == 0:
                    break
                if j_indent == 2 and j_clean.strip().endswith(":"):
                    job_id = j_clean.strip()[:-1].strip()
                    job: dict = {
                        "if": None,
                        "needs": [],
                        "runs-on": None,
                        "timeout-minutes": None,
                        "permissions": None,
                        "env": {},
                        "steps": [],
                    }
                    data["jobs"][job_id] = job
                    i += 1
                    while i < n:
                        p_raw = lines[i]
                        p_clean = _strip_comment(p_raw)
                        if not p_clean.strip():
                            i += 1
                            continue
                        p_indent = len(p_raw) - len(p_raw.lstrip(" "))
                        if p_indent <= 2:
                            break
                        if p_indent == 4:
                            pk, _, pv = p_clean.strip().partition(":")
                            pk = pk.strip()
                            pv = pv.strip()
                            if pk == "if":
                                if pv in (">-", ">", "|-", "|"):
                                    text_val, i = _parse_block_scalar(lines, i + 1, 4, folded=pv.startswith(">"))
                                    job["if"] = text_val
                                else:
                                    job["if"] = _unquote(pv)
                                    i += 1
                            elif pk == "needs":
                                if pv.startswith("[") and pv.endswith("]"):
                                    job["needs"] = [_unquote(x) for x in pv[1:-1].split(",") if x.strip()]
                                    i += 1
                                elif pv:
                                    job["needs"] = [_unquote(pv)]
                                    i += 1
                                else:
                                    i += 1
                                    while i < n:
                                        nr = lines[i]
                                        nc = _strip_comment(nr)
                                        if not nc.strip():
                                            i += 1
                                            continue
                                        if len(nr) - len(nr.lstrip(" ")) <= 4:
                                            break
                                        if nc.strip().startswith("- "):
                                            job["needs"].append(_unquote(nc.strip()[2:]))
                                        i += 1
                            elif pk == "runs-on":
                                job["runs-on"] = _unquote(pv)
                                i += 1
                            elif pk == "timeout-minutes":
                                job["timeout-minutes"] = int(pv)
                                i += 1
                            elif pk == "permissions":
                                if pv == "{}":
                                    job["permissions"] = {}
                                    i += 1
                                else:
                                    perms = {}
                                    i += 1
                                    while i < n:
                                        pr = lines[i]
                                        pc = _strip_comment(pr)
                                        if not pc.strip():
                                            i += 1
                                            continue
                                        if len(pr) - len(pr.lstrip(" ")) <= 4:
                                            break
                                        ppk, _, ppv = pc.strip().partition(":")
                                        perms[ppk.strip()] = _unquote(ppv)
                                        i += 1
                                    job["permissions"] = perms
                            elif pk == "env":
                                i += 1
                                while i < n:
                                    er = lines[i]
                                    ec = _strip_comment(er)
                                    if not ec.strip():
                                        i += 1
                                        continue
                                    if len(er) - len(er.lstrip(" ")) <= 4:
                                        break
                                    ek, _, ev = ec.strip().partition(":")
                                    job["env"][ek.strip()] = _unquote(ev)
                                    i += 1
                            elif pk == "steps":
                                i += 1
                                cur_step: dict | None = None
                                while i < n:
                                    sr = lines[i]
                                    sc = _strip_comment(sr)
                                    if not sc.strip():
                                        i += 1
                                        continue
                                    s_indent = len(sr) - len(sr.lstrip(" "))
                                    if s_indent <= 4:
                                        break
                                    stripped = sc.strip()
                                    if s_indent == 6 and stripped.startswith("- "):
                                        cur_step = {"with": {}, "env": {}}
                                        job["steps"].append(cur_step)
                                        sk, _, sv = stripped[2:].partition(":")
                                        sk = sk.strip()
                                        sv = sv.strip()
                                        if sk == "run" and sv in ("|", "|-", ">", ">-"):
                                            cur_step["run"], i = _parse_block_scalar(lines, i + 1, 6, folded=sv.startswith(">"))
                                            continue
                                        cur_step[sk] = _unquote(sv)
                                        i += 1
                                    elif cur_step is not None and s_indent == 8:
                                        sk, _, sv = stripped.partition(":")
                                        sk = sk.strip()
                                        sv = sv.strip()
                                        if sk in ("with", "env") and not sv:
                                            bucket = cur_step[sk]
                                            i += 1
                                            while i < n:
                                                wr = lines[i]
                                                wc = _strip_comment(wr)
                                                if not wc.strip():
                                                    i += 1
                                                    continue
                                                if len(wr) - len(wr.lstrip(" ")) <= 8:
                                                    break
                                                wk, _, wv = wc.strip().partition(":")
                                                wk = wk.strip()
                                                wv = wv.strip()
                                                if wv in ("|", "|-", ">", ">-"):
                                                    bucket[wk], i = _parse_block_scalar(lines, i + 1, 10, folded=wv.startswith(">"))
                                                else:
                                                    bucket[wk] = _unquote(wv)
                                                    i += 1
                                        elif sk == "run" and sv in ("|", "|-", ">", ">-"):
                                            cur_step["run"], i = _parse_block_scalar(lines, i + 1, 8, folded=sv.startswith(">"))
                                        else:
                                            cur_step[sk] = _unquote(sv)
                                            i += 1
                                    else:
                                        i += 1
                            else:
                                i += 1
                        else:
                            i += 1
                else:
                    i += 1
        else:
            i += 1
    return data


def load_workflow(path: Path) -> dict:
    text = path.read_text(encoding="utf-8")
    parsed = _parse_workflow_stdlib(text)
    if yaml is not None:
        raw = yaml.safe_load(text)
        assert isinstance(raw, dict), f"{path.name}: invalid YAML document"
        assert set(parsed["jobs"].keys()) == set(raw.get("jobs", {}).keys()), (
            f"{path.name}: stdlib parser job keys diverged from PyYAML"
        )
    return parsed


def _is_private_guarded(if_expr: str | None) -> bool:
    if not if_expr:
        return False
    return (
        "!github.event.repository.private" in if_expr
        or "github.repository == 'NassCT/ie-recomp-engine'" in if_expr
        or 'github.repository == "NassCT/ie-recomp-engine"' in if_expr
    )


def _job_transitively_guarded(job_id: str, jobs: dict, seen: set[str] | None = None) -> bool:
    seen = seen or set()
    if job_id in seen:
        return False
    seen.add(job_id)
    job = jobs[job_id]
    if _is_private_guarded(job.get("if")):
        return True
    needs = job.get("needs") or []
    if not needs:
        return False
    return all(_job_transitively_guarded(dep, jobs, set(seen)) for dep in needs)


# ---------------------------------------------------------------------------
# Encoded policy terms (kept encoded so the test file stays hygiene-clean)

_FORBIDDEN_WORDS_B64 = (
    b"Y2xhdWRl",
    b"YW50aHJvcGlj",
    b"ZGV2aW4=",
    b"Y29waWxvdA==",
    b"YW50aWdyYXZpdHk=",
    b"Z2VtaW5p",
    b"Y2hhdGdwdA==",
    b"b3BlbmFp",
    b"YWkgYXNzaXN0YW50",
)
_FORBIDDEN_TRAILERS_B64 = (
    b"Y28tYXV0aG9yZWQtYnk=",
    b"Y2xhdWRlLXNlc3Npb24=",
    b"Z2VuZXJhdGVkLWJ5",
    b"Z2VuZXJhdGVkIHdpdGg=",
)

FORBIDDEN_WORD_RE = re.compile(
    r"\b(?:" + "|".join(re.escape(base64.b64decode(x).decode("ascii")) for x in _FORBIDDEN_WORDS_B64) + r")\b",
    re.I,
)
FORBIDDEN_TRAILER_RE = re.compile(
    r"^(?:" + "|".join(re.escape(base64.b64decode(x).decode("ascii")) for x in _FORBIDDEN_TRAILERS_B64) + r")\s*:",
    re.I | re.M,
)

SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
FENCED_CODE_RE = re.compile(r"```.*?```", re.S)
INLINE_CODE_RE = re.compile(r"`[^`\n]+`")
MD_LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
HTML_SRC_RE = re.compile(r'<img[^>]+src="([^"]+)"')
EXE_URL_RE = re.compile(r"https?://[^\s)\"'>]+\.exe\b", re.I)
BROKEN_PUBLIC_DEV_RE = re.compile(r"github\.com/NassCT/ie-recomp-engine/blob/dev/", re.I)
BROKEN_CLONE_DEV_RE = re.compile(r"git\s+clone\s+-b\s+dev\s+https://github\.com/NassCT/ie-recomp-engine", re.I)


def _heading_slugs(text: str) -> set[str]:
    slugs: set[str] = set()
    for m in re.finditer(r'<a\s+id="([^"]+)"', text):
        slugs.add(m.group(1).strip().lower())
    clean = FENCED_CODE_RE.sub("", text)
    for line in clean.splitlines():
        if line.startswith("#"):
            title = line.lstrip("#").strip()
            slug = re.sub(r"[^\w\s-]", "", title.lower()).strip()
            slug = re.sub(r"\s+", "-", slug)
            if slug:
                slugs.add(slug)
    return slugs


# ---------------------------------------------------------------------------
# Workflow security & CI tests

class WorkflowPolicyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.workflow_paths = sorted(WORKFLOWS_DIR.glob("*.yml"))
        cls.workflows = {p.name: load_workflow(p) for p in cls.workflow_paths}
        cls.raw_texts = {p.name: p.read_text(encoding="utf-8") for p in cls.workflow_paths}

    def test_expected_workflows_exist(self):
        expected = {"android.yml", "build.yml", "release.yml", "shaders.yml", "tests.yml"}
        self.assertTrue(expected.issubset(self.workflows.keys()))

    def test_private_repo_guard_on_all_automatic_workflows(self):
        """No workflow may spin up paid runners on push/pull_request in the private repository."""
        for name, wf in self.workflows.items():
            triggers = set(wf["on"].keys())
            if triggers - {"workflow_dispatch"}:
                for job_id in wf["jobs"]:
                    with self.subTest(workflow=name, job=job_id):
                        self.assertTrue(
                            _job_transitively_guarded(job_id, wf["jobs"]),
                            f"{name} job '{job_id}' lacks a private-repository guard",
                        )

    def test_every_job_has_timeout_minutes(self):
        for name, wf in self.workflows.items():
            for job_id, job in wf["jobs"].items():
                with self.subTest(workflow=name, job=job_id):
                    timeout = job.get("timeout-minutes")
                    self.assertIsInstance(timeout, int, f"{name}:{job_id} missing timeout-minutes")
                    self.assertGreater(timeout, 0)
                    self.assertLessEqual(timeout, 90)

    def test_minimal_permissions_on_all_workflows(self):
        for name, wf in self.workflows.items():
            with self.subTest(workflow=name):
                self.assertEqual(wf.get("permissions"), {}, f"{name} must declare top-level permissions: {{}}")
            for job_id, job in wf["jobs"].items():
                with self.subTest(workflow=name, job=job_id):
                    perms = job.get("permissions")
                    self.assertIsInstance(perms, dict, f"{name}:{job_id} must declare explicit permissions")
                    if name == "shaders.yml" and job_id == "header":
                        self.assertEqual(perms, {"contents": "write"})
                    elif name == "codeql.yml":
                        # CodeQL uploads its results to code scanning: that needs security-events.
                        self.assertEqual(perms, {"contents": "read", "security-events": "write"})
                    else:
                        self.assertEqual(perms, {"contents": "read"})

    def test_checkout_persist_credentials_false_except_shaders(self):
        for name, wf in self.workflows.items():
            for job_id, job in wf["jobs"].items():
                for idx, step in enumerate(job["steps"]):
                    uses = step.get("uses", "")
                    if uses.startswith("actions/checkout@"):
                        with self.subTest(workflow=name, job=job_id, step=idx):
                            if name == "shaders.yml":
                                continue
                            self.assertEqual(
                                str(step.get("with", {}).get("persist-credentials", "")).lower(),
                                "false",
                                f"{name}:{job_id} checkout step #{idx} must set persist-credentials: false",
                            )

    def test_build_yml_macos_opt_in_and_sdl3_sha256(self):
        """CI-07 & CI-11: macOS job requires explicit opt-in and SDL3 tarball is SHA-256 verified."""
        wf = self.workflows["build.yml"]
        macos_input = wf["on"].get("workflow_dispatch", {}).get("inputs", {}).get("macos", {})
        self.assertEqual(macos_input.get("type"), "boolean")
        self.assertEqual(str(macos_input.get("default", "")).lower(), "false")

        macos_if = wf["jobs"]["macos"].get("if") or ""
        self.assertIn("vars.MACOS_KIT == 'true'", macos_if)
        self.assertIn("inputs.macos == true", macos_if)

        sdl_sha = wf["env"].get("SDL3_SHA256", "")
        self.assertRegex(sdl_sha, SHA256_RE)
        linux_runs = "\n".join(s.get("run", "") for s in wf["jobs"]["linux"]["steps"])
        macos_runs = "\n".join(s.get("run", "") for s in wf["jobs"]["macos"]["steps"])
        self.assertIn("sha256sum -c", linux_runs)
        self.assertIn("shasum -a 256 -c", macos_runs)

    def test_release_yml_publish_cancelled_guard_macos_and_android_check(self):
        """CI-09, CI-11, CI-14: publish guards !cancelled(), macOS gated on MACOS_KIT, Android checked."""
        wf = self.workflows["release.yml"]
        pub_if = wf["jobs"]["publish"].get("if") or ""
        self.assertIn("!cancelled()", pub_if)
        self.assertNotIn("always()", pub_if)

        macos_if = wf["jobs"]["macos"].get("if") or ""
        self.assertIn("vars.MACOS_KIT == 'true'", macos_if)

        android_steps = wf["jobs"]["android"]["steps"]
        check_idx = next(
            (i for i, s in enumerate(android_steps) if "tools/check_package.py --android" in s.get("run", "")),
            None,
        )
        upload_idx = next(
            (i for i, s in enumerate(android_steps) if s.get("uses", "").startswith("actions/upload-artifact@")),
            None,
        )
        self.assertIsNotNone(check_idx, "release.yml android job must run check_package.py --android")
        self.assertIsNotNone(upload_idx)
        assert check_idx is not None and upload_idx is not None
        self.assertLess(check_idx, upload_idx)
        check_run = android_steps[check_idx].get("run", "")
        self.assertIn("runtime.apk", check_run)
        self.assertIn("ie-recomp-kit-*-android.zip", check_run)

        self.assertRegex(wf["env"].get("SDL3_SHA256", ""), SHA256_RE)

    def test_android_yml_apt_update_and_package_check(self):
        """CI-14 & CI-18..24: apt-get update before install, and anti-game-data check before upload."""
        wf = self.workflows["android.yml"]
        steps = wf["jobs"]["android"]["steps"]
        for step in steps:
            run = step.get("run", "")
            if "apt-get install" in run:
                self.assertIn("apt-get update", run)
                self.assertLess(run.index("apt-get update"), run.index("apt-get install"))

        host_idx = next(
            (i for i, s in enumerate(steps) if "tools/android.py host" in s.get("run", "")),
            None,
        )
        template_idx = next(
            (i for i, s in enumerate(steps) if "tools/android.py template" in s.get("run", "")),
            None,
        )
        self.assertIsNotNone(host_idx, "android.yml must build libie_recomp_host.so via tools/android.py host")
        self.assertIsNotNone(template_idx, "android.yml must build runtime.apk via tools/android.py template")
        assert host_idx is not None and template_idx is not None
        self.assertLess(host_idx, template_idx, "tools/android.py host must run before tools/android.py template")

        check_idx = next(
            (i for i, s in enumerate(steps) if "tools/check_package.py --android" in s.get("run", "")),
            None,
        )
        upload_idx = next(
            (i for i, s in enumerate(steps) if s.get("uses", "").startswith("actions/upload-artifact@")),
            None,
        )
        self.assertIsNotNone(check_idx)
        self.assertIsNotNone(upload_idx)
        assert check_idx is not None and upload_idx is not None
        self.assertLess(check_idx, upload_idx)
        check_run = steps[check_idx].get("run", "")
        self.assertIn("runtime.apk", check_run)
        self.assertIn("ie-recomp-kit-*-android.zip", check_run)

    def test_tests_yml_runs_required_static_checks_and_asan(self):
        """R-44, DS-P03, UI i18n, release notes, and ASan/UBSan checks in tests.yml."""
        wf = self.workflows["tests.yml"]
        py_runs = "\n".join(s.get("run", "") for s in wf["jobs"]["python"]["steps"])
        self.assertIn("tools/shaders.py --check", py_runs)
        self.assertIn("tools/gen_known_dumps.py --check", py_runs)
        self.assertIn("tools/ui_lang.py check", py_runs)
        self.assertIn("tools/release_notes.py --check", py_runs)

        asan_job = wf["jobs"]["asan-ubsan"]
        self.assertTrue(
            any(s.get("env", {}).get("NTR_REQUIRE_ASAN") == "1" for s in asan_job["steps"]),
            "tests.yml asan-ubsan job must set NTR_REQUIRE_ASAN=1",
        )

    def test_shaders_yml_pins_dxc_sha256_and_has_no_legacy_refs(self):
        """CI-11 / SEC-S-33 / CI-18..24: dxc pinned with verified SHA-256, no ie2-dev or /home/runner."""
        wf = self.workflows["shaders.yml"]
        raw = self.raw_texts["shaders.yml"]
        self.assertNotIn("ie2-dev", raw)
        self.assertNotIn("/home/runner", raw)
        self.assertTrue(wf["env"].get("DXC_TAG", "").startswith("v"))
        self.assertTrue(wf["env"].get("DXC_ARCHIVE", "").startswith("linux_dxc_"))
        self.assertRegex(wf["env"].get("DXC_SHA256", ""), SHA256_RE)

        runs = "\n".join(s.get("run", "") for s in wf["jobs"]["header"]["steps"])
        self.assertIn('gh release download "$DXC_TAG"', runs)
        self.assertIn('echo "$DXC_SHA256  $DXC_ARCHIVE" | sha256sum -c -', runs)
        self.assertIn("tools/shaders.py --check", runs)

    def test_third_party_actions_pinned_to_full_sha(self):
        """Every third-party action (outside actions/) must be pinned to a 40-char commit SHA."""
        sha_re = re.compile(r"^[0-9a-f]{40}$")
        for name, wf in self.workflows.items():
            for job_id, job in wf["jobs"].items():
                for idx, step in enumerate(job["steps"]):
                    uses = step.get("uses", "")
                    if not uses or uses.startswith(("actions/", "./")):
                        continue
                    with self.subTest(workflow=name, job=job_id, step=idx, uses=uses):
                        self.assertIn("@", uses, f"{name}:{job_id} third-party action missing ref: {uses}")
                        ref = uses.rsplit("@", 1)[1]
                        self.assertRegex(
                            ref,
                            sha_re,
                            f"{name}:{job_id} third-party action must be pinned to a 40-char SHA: {uses}",
                        )


# ---------------------------------------------------------------------------
# CI-14: Android standalone APK & add-on anti-game-data validation

class AndroidPackageCheckTest(unittest.TestCase):
    GOOD_APK_ENTRIES = [
        "AndroidManifest.xml",
        "classes.dex",
        "resources.arsc",
        "res/mipmap-xxxhdpi/ic_launcher.png",
        "lib/arm64-v8a/libSDL3.so",
        "lib/arm64-v8a/libie_recomp_host.so",
    ]

    def _make_apk(self, tmp: Path, entries: list[str]) -> Path:
        apk = tmp / "runtime.apk"
        with zipfile.ZipFile(apk, "w") as z:
            for name in entries:
                z.writestr(name, b"x")
        return apk

    def test_standalone_clean_runtime_apk_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            apk = self._make_apk(Path(tmp), self.GOOD_APK_ENTRIES)
            self.assertEqual(check_package_problems(str(apk), android=True), [])

    def test_standalone_apk_rejects_game_artifacts(self):
        forbidden = (
            "assets/game/ie1.pak",
            "assets/game.iemod",
            "module.json",
            "lib/arm64-v8a/libmain.so",
            "lib/arm64-v8a/libie1.so",
            "lib/arm64-v8a/libie3.so",
            "assets/rom.3ds",
            "assets/rom.nds",
        )
        with tempfile.TemporaryDirectory() as tmp:
            for bad in forbidden:
                with self.subTest(bad=bad):
                    apk = self._make_apk(Path(tmp), self.GOOD_APK_ENTRIES + [bad])
                    self.assertTrue(check_package_problems(str(apk), android=True))


# ---------------------------------------------------------------------------
# Documentation link, hygiene, and content tests

class DocumentationTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.readme_files = [
            ROOT / "README.md",
            ROOT / "README.fr.md",
            ROOT / "docs" / "lang" / "README.it.md",
            ROOT / "docs" / "lang" / "README.ja.md",
            ROOT / "docs" / "lang" / "README.es.md",
            ROOT / "docs" / "lang" / "README.de.md",
        ]
        cls.release_note_files = [
            ROOT / "release-notes" / f"{lang}.md"
            for lang in ("en", "fr", "it", "ja", "es", "de")
        ]
        cls.doc_files = sorted(
            list(ROOT.glob("README*.md"))
            + [ROOT / "THIRD_PARTY_NOTICES.md"]
            + list(DOCS_DIR.rglob("*.md"))
        )
        cls.all_checked_md = sorted(
            set(cls.doc_files + [ROOT / "CHANGELOG.md"] + list((ROOT / "release-notes").glob("*.md")))
        )

    def test_six_readmes_exist_and_cross_link_at_top(self):
        for readme in self.readme_files:
            with self.subTest(readme=readme.relative_to(ROOT).as_posix()):
                self.assertTrue(readme.is_file(), f"Missing {readme}")
                top = "\n".join(readme.read_text(encoding="utf-8").splitlines()[:10])
                links = {
                    (readme.parent / m.group(1).split("#", 1)[0]).resolve()
                    for m in MD_LINK_RE.finditer(top)
                    if not m.group(1).startswith(("http://", "https://", "#"))
                }
                for other in self.readme_files:
                    if other != readme:
                        self.assertIn(
                            other.resolve(),
                            links,
                            f"{readme.relative_to(ROOT)} top bar must link to {other.relative_to(ROOT)}",
                        )

    def test_all_local_relative_links_exist(self):
        slug_cache: dict[Path, set[str]] = {}

        def slugs_of(path: Path) -> set[str]:
            if path not in slug_cache:
                slug_cache[path] = _heading_slugs(path.read_text(encoding="utf-8"))
            return slug_cache[path]

        broken: list[str] = []
        for md in self.doc_files:
            rel_md = md.relative_to(ROOT).as_posix()
            text = FENCED_CODE_RE.sub("", md.read_text(encoding="utf-8"))
            text = INLINE_CODE_RE.sub("", text)
            targets = [m.group(1).strip() for m in MD_LINK_RE.finditer(text)]
            targets.extend(m.group(1).strip() for m in HTML_SRC_RE.finditer(text))
            for raw_target in targets:
                if raw_target.startswith(("http://", "https://", "mailto:")):
                    continue
                path_part, _, frag = raw_target.partition("#")
                path_part = path_part.split("?", 1)[0]
                if not path_part:
                    if frag and frag.lower() not in slugs_of(md):
                        broken.append(f"{rel_md}: missing anchor #{frag}")
                    continue
                resolved = (md.parent / path_part).resolve()
                if not resolved.exists():
                    broken.append(f"{rel_md}: broken link -> {raw_target}")
                elif frag and resolved.suffix.lower() == ".md":
                    if frag.lower() not in slugs_of(resolved):
                        broken.append(f"{rel_md}: missing anchor #{frag} in {path_part}")
        self.assertEqual(broken, [], "Broken documentation links:\n" + "\n".join(broken))

    def test_no_direct_exe_links_or_broken_public_dev_links(self):
        for md in self.all_checked_md:
            rel = md.relative_to(ROOT).as_posix()
            text = md.read_text(encoding="utf-8")
            with self.subTest(file=rel):
                self.assertIsNone(EXE_URL_RE.search(text), f"{rel} contains a direct .exe URL")
                self.assertIsNone(BROKEN_PUBLIC_DEV_RE.search(text), f"{rel} contains broken /blob/dev/ public link")
                self.assertIsNone(BROKEN_CLONE_DEV_RE.search(text), f"{rel} clones -b dev from public repo")

    def test_no_forbidden_attributions_in_docs_or_workflows(self):
        targets = list(self.all_checked_md) + sorted(WORKFLOWS_DIR.glob("*.yml"))
        for path in targets:
            rel = path.relative_to(ROOT).as_posix()
            text = path.read_text(encoding="utf-8")
            with self.subTest(file=rel):
                self.assertIsNone(FORBIDDEN_WORD_RE.search(text), f"{rel} contains a forbidden mention")
                self.assertIsNone(FORBIDDEN_TRAILER_RE.search(text), f"{rel} contains a forbidden trailer")

    def test_key_documentation_updates(self):
        bot_md = (DOCS_DIR / "development" / "BOT.md").read_text(encoding="utf-8")
        self.assertIn("git clone -b main https://github.com/NassCT/ie-recomp-engine.git", bot_md)

        dev_md = (DOCS_DIR / "development" / "DEVELOPMENT.md").read_text(encoding="utf-8")
        self.assertIn("MSVC is not supported", dev_md)
        self.assertIn("Ninja", dev_md)
        self.assertIn("shaders.py --check", dev_md)
        self.assertIn("test_recomp_diff.py", dev_md)
        self.assertIn("NTR_REQUIRE_ASAN", dev_md)
        self.assertIn("ie2fr,ie2en,ie2it,ie2es,ie1,ie1en,ie1it,ie1es,ie1jp", dev_md)

        android_md = (DOCS_DIR / "development" / "ANDROID.md").read_text(encoding="utf-8")
        self.assertIn("io.github.nassct.ierecomp", android_md)
        self.assertIn(".iemod", android_md)
        self.assertIn("NTR_MODULE_ABI_VERSION", android_md)
        self.assertIn("check_package.py --android", android_md)
        self.assertIn("SaveBackupManager", android_md)

        fr_ui_md = (DOCS_DIR / "ie2" / "interface-francais.md").read_text(encoding="utf-8")
        self.assertIn("anglais (`en`)** est la langue par défaut", fr_ui_md)
        for code in ("`en`", "`fr`", "`it`", "`ja`", "`es`", "`de`"):
            self.assertIn(code, fr_ui_md)

        readme_fr = (ROOT / "README.fr.md").read_text(encoding="utf-8")
        self.assertIn("https://github.com/NassCT/ie-recomp/releases/latest", readme_fr)
        self.assertIn("Inazuma Eleven 2 : Tempête de Feu", readme_fr)
        self.assertIn("Inazuma Eleven 2 : Tempête de Glace", readme_fr)
        self.assertIn("Écran large", readme_fr)
        self.assertIn("sauvegardes rapides", readme_fr)

        cartridge_codes = (
            "BEEF", "BEBF", "BEEP", "BEBP", "BEEI", "BEBI", "BEES", "BEBS",
            "YEEF", "YEEP", "YEEI", "YEES", "YEEJ",
        )
        preview_labels = {
            "README.md": "Preview",
            "README.fr.md": "Aperçu",
            "README.it.md": "Anteprima",
            "README.ja.md": "プレビュー",
            "README.es.md": "Vista previa",
            "README.de.md": "Vorschau",
        }
        fps_tokens = {
            "README.md": "30 fps",
            "README.fr.md": "30 i/s",
            "README.it.md": "30 fps",
            "README.ja.md": "30 fps",
            "README.es.md": "30 fps",
            "README.de.md": "30-fps",
        }
        for readme in self.readme_files:
            text = readme.read_text(encoding="utf-8")
            with self.subTest(readme=readme.name):
                for code in cartridge_codes:
                    self.assertIn(f"`{code}`", text, f"{readme.name} missing cartridge code {code}")
                self.assertIn(preview_labels[readme.name], text, f"{readme.name} missing YEEJ Preview badge")
                self.assertIn("MSL 2.3", text)
                self.assertIn("16:10", text)
                self.assertIn(fps_tokens[readme.name], text)
                self.assertIn("SAF", text)

        notices = (ROOT / "THIRD_PARTY_NOTICES.md").read_text(encoding="utf-8")
        for item in (
            "SDL3", "Dear ImGui", "FSR 1", "SMAA", "FXAA", "ds-decomp",
            "Barlow Semi Condensed", "Kanit", "Noto Sans JP", "Atkinson Hyperlegible", "Rubik",
        ):
            self.assertIn(item, notices, f"THIRD_PARTY_NOTICES.md missing {item}")

        for note in self.release_note_files:
            with self.subTest(release_note=note.name):
                self.assertTrue(note.is_file(), f"Missing {note}")
                self.assertIn("## 0.1.62", note.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
