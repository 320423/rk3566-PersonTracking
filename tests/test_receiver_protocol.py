import json
import socket
import struct
import subprocess
import tempfile
import time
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


def receive_frame(connection):
    metadata_size = struct.unpack("!I", receive_exact(connection, 4))[0]
    metadata = json.loads(receive_exact(connection, metadata_size))
    return metadata, receive_exact(connection, metadata["jpeg_size"])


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
                        metadata, jpeg = receive_frame(connection)
                        tracked, second_jpeg = receive_frame(connection)
                        # 控制命令可能与上一条粘连，也可能分两次到达。
                        command = struct.pack("!4s6I", b"WVA1", 4, 1, 150, 200, 600, 730)
                        connection.sendall(b"XXXX" + command[4:] + command[:9])
                        time.sleep(0.02)
                        connection.sendall(command[9:])
                        armed, _ = receive_frame(connection)
                        connection.sendall(struct.pack("!4s6I", b"WVA1", 5, 1, 0, 0, 0, 0))
                        connection.sendall(struct.pack("!4s6I", b"WVA1", 5, 0, 0, 0, 0, 0))
                        cleared, _ = receive_frame(connection)

                    self.assertEqual(metadata["frame_id"], 42)
                    self.assertNotIn("person_predictions", metadata)
                    self.assertFalse(metadata["alarm"]["enabled"])
                    self.assertEqual(armed["alarm"], {
                        "revision": 5, "enabled": True, "active": True, "zone": [150, 200, 600, 730],
                    })
                    self.assertEqual(cleared["alarm"], {
                        "revision": 6, "enabled": False, "active": False, "zone": [0, 0, 0, 0],
                    })
                    self.assertEqual(
                        metadata["detections"],
                        [{"class_id": 7, "score": 0.875, "x": 1, "y": 2, "w": 3, "h": 4}],
                    )
                    self.assertIsInstance(metadata["timestamp_ms"], int)
                    self.assertEqual(jpeg, original)
                    self.assertTrue(jpeg.startswith(b"\xff\xd8"))
                    self.assertTrue(jpeg.endswith(b"\xff\xd9"))
                    self.assertEqual(second_jpeg, original)
                    self.assertEqual(tracked["frame_id"], 43)
                    self.assertEqual(tracked["detections"], [
                        {"class_id": 0, "track_id": 12, "score": 0.31, "x": 5, "y": 6, "w": 7, "h": 8}
                    ])
                    self.assertEqual(tracked["person_predictions"], [
                        {"track_id": 9, "x": 20, "y": 30, "w": 40, "h": 50}
                    ])
                    self.assertEqual(process.wait(timeout=3), 0)
                finally:
                    if process.poll() is None:
                        process.kill()
                        process.wait()


if __name__ == "__main__":
    unittest.main()
