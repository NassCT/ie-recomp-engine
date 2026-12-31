"""Android backup policy: explicit, canonical player files only, no game data."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
RES = ROOT / "android/app/src/main/res"
MANIFEST = ROOT / "android/app/src/main/AndroidManifest.xml"
NS = "{http://schemas.android.com/apk/res/android}"

# Independently enumerate the currently offered cartridge editions. An added
# edition needs deliberate review of its save names and the backup policy.
DS = {
    "ie1": (), "ie1en": (), "ie1es": (), "ie1it": (), "ie1jp": (),
    "ie2firestorm": ("ie2",), "ie2blizzard": ("ie2glace",),
    "ie2firestorm-en": (), "ie2blizzard-en": (),
    "ie2firestorm-es": (), "ie2blizzard-es": (),
    "ie2firestorm-it": (), "ie2blizzard-it": (),
}
IE3 = {
    "ie3ogre": "ina3O_save", "ie3ogre-esit": "ina3O_save",
    "ie3bomb": "ina3B_save", "ie3bomb-esit": "ina3B_save",
    "ie3spark": "ina3S_save", "ie3spark-esit": "ina3S_save",
}
DOMAINS = {"root", "file", "database", "sharedpref", "external",
           "device_root", "device_file", "device_database", "device_sharedpref"}


def expected_paths() -> set[str]:
    paths = set()
    for module, legacy in DS.items():
        for stem in (module, *legacy):
            paths.add(f"data/{module}/{stem}.ini")
            for ext in ("sav", "iesave", "achievements.json", "label.json", "marks.json"):
                paths.add(f"data/{module}/saves/{stem}.{ext}")
    for module, stem in IE3.items():
        parent = f"data/{module}/saves"
        save = f"{parent}/{module}"
        paths.update((f"data/{module}/{module}.ini", f"{save}/save/{stem}.dat",
                      f"{save}/save/{stem}.iesave", f"{save}/save_secure_value_0.bin",
                      f"{save}/achievements.json", f"{parent}/{module}.marks.json",
                      f"{parent}/{module}.origin.json", f"{parent}/{module}.label.json"))
    return paths


class AndroidBackupRulesTest(unittest.TestCase):
    def test_manifest_points_to_both_policies(self):
        app = ET.parse(MANIFEST).getroot().find("application")
        self.assertEqual(app.get(NS + "allowBackup"), "true")
        self.assertEqual(app.get(NS + "fullBackupContent"), "@xml/backup_rules")
        self.assertEqual(app.get(NS + "dataExtractionRules"), "@xml/data_extraction_rules")

    def test_old_devices_have_no_automatic_unencrypted_backup(self):
        base = ET.parse(RES / "xml/backup_rules.xml").getroot()
        self.assertEqual(base.tag, "full-backup-content")
        self.assertEqual(base.findall("include"), [])
        self.assertEqual({(el.get("domain"), el.get("path")) for el in base.findall("exclude")},
                         {(domain, ".") for domain in DOMAINS})

    def assert_allowlist(self, section: ET.Element, encrypted: bool) -> None:
        children = list(section)
        self.assertTrue(all(child.tag == "include" for child in children), "only precisely included files are eligible")
        self.assertEqual(len(children), 138, "review policy deliberately when support changes")
        paths = {child.get("path") for child in children}
        self.assertEqual(len(paths), len(children), "no duplicates")
        self.assertEqual(paths, expected_paths())
        self.assertEqual({path.split("/")[1] for path in paths}, set(DS) | set(IE3))
        for child in children:
            self.assertEqual(child.get("domain"), "file")
            self.assertEqual(child.get("requireFlags"), "clientSideEncryption" if encrypted else None)
            path = child.get("path")
            self.assertTrue(path.startswith("data/"))
            self.assertNotIn("*", path)
            self.assertNotIn("..", path)
            self.assertFalse(any(word in path.lower() for word in (".part", ".tmp", ".lock", "history", "backup", "savestate", "online.json", "cartridge", "module.json", "kit", "token", "account", "launcher.json", "no_backup", ".rom", ".nds", ".3ds", ".so", ".pak")))

    def test_encrypted_api28_to30_and_explicit_api31_modes(self):
        v28 = ET.parse(RES / "xml-v28/backup_rules.xml").getroot()
        self.assertEqual(v28.tag, "full-backup-content")
        self.assert_allowlist(v28, encrypted=True)
        modern = ET.parse(RES / "xml/data_extraction_rules.xml").getroot()
        self.assertEqual(modern.tag, "data-extraction-rules")
        self.assertEqual([el.tag for el in modern], ["cloud-backup", "device-transfer"])
        self.assertEqual(modern.find("cloud-backup").get("disableIfNoEncryptionCapabilities"), "true")
        self.assert_allowlist(modern.find("cloud-backup"), encrypted=False)
        self.assert_allowlist(modern.find("device-transfer"), encrypted=False)

    def test_ds_catalog_and_generated_resources_match_reviewed_paths(self):
        actual = set()
        for p in (ROOT / "config").glob("ie*/dumps.json"):
            catalog = json.loads(p.read_text(encoding="utf-8"))
            for dump in catalog["dumps"]:
                if dump.get("supported", dump["variant"] == catalog["canonical"]):
                    actual.add(dump.get("stem") or catalog["short_name"])
        self.assertEqual(actual, set(DS), "a new supported DS edition needs a backup policy review")
        spec = importlib.util.spec_from_file_location("android_backup_rules", ROOT / "tools/android_backup_rules.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertEqual(set(module.save_paths()), expected_paths())
        for rel, text in module.rules().items():
            self.assertEqual((RES / rel).read_text(encoding="utf-8"), text)
        check = subprocess.run([sys.executable, str(ROOT / "tools/android_backup_rules.py")],
                               capture_output=True, text=True, timeout=30)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)


if __name__ == "__main__":
    unittest.main()
