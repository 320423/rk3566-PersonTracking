import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class DetectorTest(unittest.TestCase):
    def test_decodes_one_yolo_box(self):
        flags = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "opencv4"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout.split()

        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / "test_detector"
            build = subprocess.run(
                [
                    "g++", "-std=c++11", "-I.", "-Iinclude",
                    "tests/test_detector.cpp", "src/rknn_detector.cpp",
                    "-o", str(executable), *flags,
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)
            run = subprocess.run([str(executable)], cwd=ROOT, capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, run.stderr)


if __name__ == "__main__":
    unittest.main()
