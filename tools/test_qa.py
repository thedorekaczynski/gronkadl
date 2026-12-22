"""Exercise QA output handling with a stub build that stops before tests."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


@unittest.skipUnless(sys.platform == "win32", "Windows PowerShell")
class OutputFolderTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        (self.root / "tools").mkdir()
        shutil.copyfile(Path(__file__).with_name("qa.ps1"), self.root / "tools/qa.ps1")
        (self.root / "build.ps1").write_text("Write-Host 'stub build'\nexit 7\n")

    def run_qa(self, path):
        return subprocess.run(["powershell", "-NoProfile", "-File", "tools/qa.ps1", "-Out", str(path)],
                              cwd=self.root, capture_output=True, text=True, timeout=30)

    def test_reruns_leave_existing_files_and_wildcard_neighbors_alone(self):
        out = self.root / "qa [1]"
        neighbor = self.root / "qa 1"
        neighbor.mkdir()
        (neighbor / "keep").write_text("neighbor")
        first = self.run_qa(out.name)
        self.assertIn("QA FAILED: build", first.stdout, first.stderr)
        self.assertIn("stub build", (out / "build.log").read_text())
        (out / "summary.txt").write_text("existing summary")
        (out / "tests-scratch").mkdir()
        (out / "tests-scratch/keep").write_text("existing data")
        again = self.run_qa(out)
        self.assertIn("QA FAILED: build", again.stdout, again.stderr)
        self.assertEqual((out / "summary.txt").read_text(), "existing summary")
        self.assertEqual((out / "tests-scratch/keep").read_text(), "existing data")
        self.assertEqual((neighbor / "keep").read_text(), "neighbor")
        self.assertEqual(len(list(out.glob("run-*/summary.txt"))), 1)

    def test_existing_file_stops_before_build(self):
        out = self.root / "keep.txt"
        out.write_text("keep")
        result = self.run_qa(out)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn("QA output:", result.stdout)
        self.assertEqual(out.read_text(), "keep")
