import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class PersonTrackerTest(unittest.TestCase):
    def test_person_sequences(self):
        self.run_module("person_tracker")

    def test_intrusion_alarm(self):
        self.run_module("intrusion_alarm")

    def run_module(self, name):
        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "opencv4"], text=True
        ).split()
        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / ("test_" + name)
            subprocess.run(
                ["g++", "-std=c++11", "-Iinclude", f"tests/test_{name}.cpp",
                 f"src/{name}.cpp", "-o", str(executable), *flags],
                cwd=ROOT, check=True,
            )
            subprocess.run([str(executable)], cwd=directory, timeout=5, check=True)
