import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class AppLinkTest(unittest.TestCase):
    def test_all_board_modules_link_together(self):
        flags = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "opencv4"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout.split()
        qt_flags = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "Qt5Widgets", "Qt5DBus"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout.split()

        with tempfile.TemporaryDirectory() as directory:
            stub = Path(directory) / "rknn_stub.o"
            compile_stub = subprocess.run(
                [
                    "g++", "-std=c++11", "-I.", "-Iinclude",
                    "-Dmain=rknn_stub_test_main", "-c", "tests/test_detector.cpp",
                    "-o", str(stub), *flags,
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
            )
            self.assertEqual(compile_stub.returncode, 0, compile_stub.stderr)

            build = subprocess.run(
                [
                    "g++", "-std=c++11", "-pthread", "-fPIC", "-I.", "-Iinclude",
                    "src/main.cpp", "src/dashboard.cpp", "src/latest_frame_camera.cpp",
                    "src/rknn_detector.cpp", "src/person_tracker.cpp", "src/intrusion_alarm.cpp",
                    "src/receiver_client.cpp", str(stub),
                    "-o", str(Path(directory) / "camera_detect"), *flags, *qt_flags,
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)


if __name__ == "__main__":
    unittest.main()
