import importlib.util
import json
import socket
import socketserver
import struct
import threading
import time
import unittest
import urllib.error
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

    def post_alarm(self, config, origin=None):
        headers = {"Content-Type": "application/json"}
        if origin:
            headers["Origin"] = origin
        req = urllib.request.Request(self.url.replace("/frame", "/alarm"),
                                     json.dumps(config).encode(), headers=headers)
        try:
            with urllib.request.urlopen(req, timeout=3) as response:
                return response.status
        except urllib.error.HTTPError as error:
            error.close()
            return error.code

    def test_alarm_control_and_board_confirmation(self):
        jpeg = (ROOT / "models/camera-frame.jpg").read_bytes()
        current = {"revision": 0, "enabled": False, "active": False, "zone": [200, 300, 800, 1000]}
        change = {"revision": 0, "enabled": True, "zone": [120, 230, 900, 800]}
        self.assertEqual(self.post_alarm(change), 503)
        self.assertEqual(self.post_alarm(change, "http://other.invalid"), 403)
        for key, invalid in (("enabled", 1), ("revision", False), ("zone", [0, 0, 40, 500]),
                             ("zone", [0, 0, 1001, 500]), ("zone", [20, 20])):
            self.assertEqual(self.post_alarm({**change, key: invalid}), 400)

        def send(frame_id, alarm):
            meta = json.dumps({"frame_id": frame_id, "jpeg_size": len(jpeg),
                               "timestamp_ms": 0, "detections": [], "alarm": alarm}).encode()
            sock.sendall(struct.pack("!I", len(meta)) + meta + jpeg)
            deadline = time.monotonic() + 2
            while web.state.status()["frame_id"] != frame_id and time.monotonic() < deadline:
                time.sleep(0.01)
            with urllib.request.urlopen(self.url, timeout=3) as response:
                self.assertEqual(json.loads(response.headers["X-Frame-Metadata"])["alarm"], alarm)

        with socketserver.TCPServer(("127.0.0.1", 0), web.BoardHandler) as receiver:
            receiver.timeout = 3
            thread = threading.Thread(target=receiver.handle_request)
            thread.start()
            try:
                with socket.create_connection(receiver.server_address, timeout=3) as sock:
                    send(0, current)
                    self.assertEqual(self.post_alarm(change), 202)
                    self.assertEqual(self.post_alarm(change), 409)
                    send(1, current)
                    self.assertEqual(web.recv_exact(sock, 28),
                                     struct.pack("!4s6I", b"WVA1", 0, 1, *change["zone"]))
                    self.assertEqual(web.state.status()["alarm"], current)
                    send(2, {**change, "active": True, "revision": 1})
                    self.assertTrue(web.state.status()["alarm"]["active"])
                    self.assertEqual(self.post_alarm(change), 409)
                    clear = {"enabled": False, "revision": 1, "zone": [0, 0, 0, 0]}
                    self.assertEqual(self.post_alarm({**clear, "enabled": True}), 400)
                    self.assertEqual(self.post_alarm(clear), 202)
                    send(3, {**change, "active": True, "revision": 1})
                    self.assertEqual(web.recv_exact(sock, 28),
                                     struct.pack("!4s6I", b"WVA1", 1, 0, 0, 0, 0, 0))
                    send(4, {**clear, "active": False, "revision": 2})
                    self.assertFalse(web.state.status()["alarm"]["active"])
                    self.assertEqual(self.post_alarm({**change, "enabled": False, "revision": 2}), 202)
            finally:
                thread.join(timeout=3)
        self.assertIsNone(web.state.pending)
        self.assertIsNone(web.state.status()["alarm"])

    def test_interrupted_transfers_clear_old_frame_and_allow_reconnect(self):
        jpeg = (ROOT / "models/camera-frame.jpg").read_bytes()
        predictions = [{"track_id": 7, "x": 100, "y": 15, "w": 64, "h": 132}]
        metadata = json.dumps({"frame_id": 0, "timestamp_ms": 1, "jpeg_size": len(jpeg),
                               "person_predictions": predictions,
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
                            snapshot = json.loads(response.headers["X-Frame-Metadata"])
                            self.assertEqual(snapshot["person_predictions"], predictions)
                        self.assertEqual(web.state.status()["detection_count"], 1)
                        self.assertEqual(web.state.status()["person_predictions"], predictions)
                        # 恢复实测时省略预测字段，必须立即清除上一帧的预测。
                        actual = [{"class_id": 0, "track_id": 7, "score": 0.31,
                                   "x": 110, "y": 12, "w": 65, "h": 131}]
                        observed = json.dumps({"frame_id": 1, "timestamp_ms": 2, "jpeg_size": len(jpeg),
                                               "detections": actual}).encode()
                        sock.sendall(struct.pack("!I", len(observed)) + observed + jpeg)
                        deadline = time.monotonic() + 3
                        while web.state.status()["frame_id"] != 1 and time.monotonic() < deadline:
                            time.sleep(0.01)
                        with urllib.request.urlopen(self.url, timeout=3) as response:
                            self.assertEqual(json.loads(response.headers["X-Frame-Metadata"]),
                                             {"frame_id": 1, "detections": actual})
                        self.assertEqual(web.state.status()["person_predictions"], [])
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
