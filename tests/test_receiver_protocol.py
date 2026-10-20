import json
import socket
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def receive_exact(connection, size):
    data = bytearray()
    while len(data) < size:
        chunk = connection.recv(size - len(data))
        if not chunk:
            raise AssertionError("connection closed before packet was complete")
        data.extend(chunk)
    return bytes(data)


class ReceiverProtocolTest(unittest.TestCase):
    def test_frame_matches_web_receiver_protocol(self):
        flags = subprocess.run(
            ["pkg-config", "--cflags", "--libs", "opencv4"],
            check=True,
            capture_output=True,
            text=True,
        ).stdout.split()

        with tempfile.TemporaryDirectory() as directory:
            executable = Path(directory) / "send_frame"
            # A camera JPEG with an APP marker must survive transmission byte for byte.
            original = (ROOT / "models/camera-frame.jpg").read_bytes()
            marker = b"camera-native-test"
            original = original[:2] + b"\xff\xef" + struct.pack("!H", len(marker)+2) + marker + original[2:]
            source = Path(directory) / "camera.jpg"
            source.write_bytes(original)
            build = subprocess.run(
                [
                    "g++", "-std=c++11", "-I.", "-Iinclude",
                    "tests/send_frame.cpp", "src/receiver_client.cpp",
                    "-o", str(executable), *flags,
                ],
                cwd=ROOT,
                capture_output=True,
                text=True,
            )
            self.assertEqual(build.returncode, 0, build.stderr)

            with socket.socket() as server:
                server.bind(("127.0.0.1", 0))
                server.listen(1)
                server.settimeout(3)
                process = subprocess.Popen(
                    [str(executable), str(server.getsockname()[1]), str(source)], cwd=ROOT
                )
                try:
                    connection, _ = server.accept()
                    with connection:
                        connection.settimeout(3)
                        metadata_size = struct.unpack("!I", receive_exact(connection, 4))[0]
                        metadata = json.loads(receive_exact(connection, metadata_size))
                        jpeg = receive_exact(connection, metadata["jpeg_size"])

                    self.assertEqual(metadata["frame_id"], 42)
                    self.assertEqual(
                        metadata["detections"],
                        [{"class_id": 7, "score": 0.875, "x": 1, "y": 2, "w": 3, "h": 4}],
                    )
                    self.assertIsInstance(metadata["timestamp_ms"], int)
                    self.assertEqual(jpeg, original)
                    self.assertTrue(jpeg.startswith(b"\xff\xd8"))
                    self.assertTrue(jpeg.endswith(b"\xff\xd9"))
                    self.assertEqual(process.wait(timeout=3), 0)
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()


if __name__ == "__main__":
    unittest.main()
