# SPDX-License-Identifier: AGPL-3.0-only
"""The release zip's autorun is signed, its files are checked and its boot
hands the sample-base folder to the SD boot scripts."""
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import make_release  # noqa: E402


@unittest.skipUnless((ROOT / "build/deps/JUCE/LICENSE.md").is_file(), "dependencies not fetched")
class ReleaseTests(unittest.TestCase):
    def collect(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "sample-base"
            binary.write_bytes(b"\x7fELF not really")
            return make_release.collect(binary, "v0.1.0", "0123456789ab")

    def test_autorun_is_signed_and_starts_the_sample_base_folder(self):
        files = self.collect()
        script, manifest = files["autorun/autorun.sh"].decode(), files["autorun/autorun.json"].decode()
        self.assertEqual(files["autorun/autorun.check"].decode(), make_release.device().autorun_check(manifest, script))
        self.assertIn('sd-boot.sh" "$D/sample-base"', script)
        self.assertTrue(script.startswith("#!/bin/sh\n"))

    def test_checksums_cover_what_sd_worker_copies(self):
        files = self.collect()
        listed = {}
        for line in files["autorun/sample-base/SHA256SUMS"].decode().splitlines():
            digest, name = line.split("  ")
            listed[name] = digest
        self.assertEqual(set(listed), {"sample-base", "restore-stock.sh", "sd-boot.sh", "sd-worker.sh", "sd-update.sh"})
        for name, digest in listed.items():
            self.assertEqual(hashlib.sha256(files["autorun/sample-base/" + name]).hexdigest(), digest)
        self.assertEqual(files["autorun/sample-base/app"], b"demos\n")

    def test_opensampl_includes_developer_mode_launcher(self):
        with tempfile.TemporaryDirectory() as temp:
            binary = Path(temp) / "sample-base"
            binary.write_bytes(b"\x7fELF not really")
            stem_runtime = Path(temp) / "runtime"
            for name in make_release.STEM_FILES:
                path = stem_runtime / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"test payload")
            files = make_release.collect(binary, "v0.1.0", "0123456789ab", "opensampl", stem_runtime)
            (stem_runtime / "Models/vocals.onnx").unlink()
            with self.assertRaisesRegex(ValueError, "Models/vocals.onnx"):
                make_release.collect(binary, "v0.1.0", "0123456789ab", "opensampl", stem_runtime)
        self.assertEqual({name for name in files if name.startswith(make_release.STEM_PREFIX)},
                         {make_release.STEM_PREFIX + name for name in make_release.STEM_FILES})
        self.assertNotIn("tools/install_stem_pack.py", files)
        self.assertIn(b"Copy the autorun and SamplOS folders", files["README.txt"])
        self.assertIn(b'/autorun/sample-base', files["autorun.sh"])
        self.assertIn(b'/sd-boot.sh', files["autorun.sh"])
        self.assertIn(b'6.18.59-imb-2026-10-26-rt9', files["autorun/sample-base/sd-worker.sh"])
        self.assertIn("CHANGELOG.md", files)
        self.assertIn("manual-images/main.png", files)
        self.assertIn(b"## External MIDI", files["MANUAL.md"])
        for name, contents in files.items():
            make_release.scan(name, contents)

    def test_nothing_private_ships(self):
        files = self.collect()
        for name, data in files.items():
            make_release.scan(name, data)
        self.assertIn(b"v0.1.0", files["README.txt"])


if __name__ == "__main__":
    unittest.main()
