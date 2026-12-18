import importlib.util
import json
import socket
import socketserver
import struct
import threading
import time
import unittest
import urllib.request
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location("web_receiver", ROOT / "web" / "web_receiver.py")
web = importlib.util.module_from_spec(spec)
spec.loader.exec_module(web)


class WebFrameTest(unittest.TestCase):
    def setUp(self):
        web.state = web.State()
        self.server = ThreadingHTTPServer(("127.0.0.1", 0), web.Handler)
        self.thread = threading.Thread(target=self.server.serve_forever)
        self.thread.start()
        self.url = "http://127.0.0.1:%d/api/frame" % self.server.server_port

    def tearDown(self):
        self.server.shutdown()
        self.server.server_close()
        self.thread.join()

    def test_frame_and_boxes_are_one_snapshot_without_reencoding(self):
        original = (ROOT / "models/camera-frame.jpg").read_bytes()
        targets = [{"class_id": 0, "score": 0.75, "x": 10, "y": 20, "w": 30, "h": 40}]
        with web.state.lock:
            web.state.jpeg = original
            web.state.frame_id = 12
            web.state.targets = targets
        with urllib.request.urlopen(self.url) as response:
            self.assertEqual(response.read(), original)
            self.assertEqual(json.loads(response.headers["X-Frame-Metadata"]),
                             {"frame_id": 12, "detections": targets})
            self.assertEqual(response.headers["Cache-Control"], "no-store")

    def test_no_frame_returns_no_content(self):
        with urllib.request.urlopen(self.url) as response:
            self.assertEqual(response.status, 204)
            self.assertEqual(response.read(), b"")

    def test_interrupted_transfers_clear_old_frame_and_allow_reconnect(self):
        jpeg = (ROOT / "models/camera-frame.jpg").read_bytes()
        metadata = json.dumps({"frame_id": 0, "timestamp_ms": 1, "jpeg_size": len(jpeg),
                               "detections": [{"class_id": 37, "score": 0.304}]}).encode()
        packet = struct.pack("!I", len(metadata)) + metadata + jpeg
        with socketserver.TCPServer(("127.0.0.1", 0), web.BoardHandler) as receiver:
            thread = threading.Thread(target=receiver.serve_forever, args=(0.05,))
            thread.start()
            try:
                for cut in (2, 8, len(packet) - 3, 0):
                    with self.subTest(cut=cut), socket.create_connection(receiver.server_address, timeout=3) as sock:
                        sock.sendall(packet)
                        deadline = time.monotonic() + 3
                        while web.state.status()["frame_id"] is None and time.monotonic() < deadline:
                            time.sleep(0.01)
                        with urllib.request.urlopen(self.url, timeout=3) as response:
                            self.assertEqual(response.read(), jpeg)
                        sock.sendall(packet[:cut])
                        sock.shutdown(socket.SHUT_WR)
                        self.assertEqual(sock.recv(1), b"")
                    self.assertEqual(web.state.status(), web.State().status())
                    with urllib.request.urlopen(self.url, timeout=3) as response:
                        self.assertEqual(response.status, 204)
            finally:
                receiver.shutdown()
                thread.join()


if __name__ == "__main__":
    unittest.main()
