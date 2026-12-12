"""Exercise the same-directory commit used by project recovery."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class ProjectRecoveryTests(unittest.TestCase):
    def test_interrupted_stage_and_failed_commit_preserve_previous_snapshot(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            tool = folder / "commit-snapshot"
            subprocess.run(
                [os.environ.get("CXX", "c++"), "-std=c++17", "-I", str(ROOT / "src"),
                 "-x", "c++", "-", "-o", str(tool)],
                input="""#include "opensampl/project_recovery.h"
int main(int argc, char** argv) {
    return argc == 4 && opensampl_project_recovery::replaceSnapshot(argv[1], argv[2], argv[3])
        ? 0 : 1;
}
""",
                text=True,
                check=True,
            )
            snapshot = folder / "session.osampl"
            staged = folder / "session.osampl.tmp"
            named_project = folder / "named.osampl"
            snapshot.write_text("previous recovery")
            named_project.write_text("last manual save")
            staged.write_text("partial write")
            self.assertEqual(snapshot.read_text(), "previous recovery")

            staged.unlink()
            self.assertNotEqual(subprocess.run([tool, staged, snapshot, folder]).returncode, 0)
            self.assertEqual(snapshot.read_text(), "previous recovery")

            staged.write_text("complete recovery")
            subprocess.run([tool, staged, snapshot, folder], check=True)
            self.assertEqual(snapshot.read_text(), "complete recovery")
            self.assertFalse(staged.exists())
            self.assertEqual(named_project.read_text(), "last manual save")
