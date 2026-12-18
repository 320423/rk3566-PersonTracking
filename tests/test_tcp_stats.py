import csv
import json
import queue
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class TcpStatsTest(unittest.TestCase):
    def collect(self, directory, packets):
        output = Path(directory) / "frames.csv"
        process = subprocess.Popen(
            [sys.executable, "-u", str(ROOT / "web/tcp_stats_receiver.py"),
             "--bind", "127.0.0.1", "--port", "0", "--csv", str(output)],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        try:
            # The readiness line reports the OS-assigned port, without a race
            # between reserving a test port and launching the receiver.
            lines = queue.Queue()
            reader = threading.Thread(target=lambda: lines.put(process.stdout.readline()), daemon=True)
            reader.start()
            try:
                ready = lines.get(timeout=3).strip()
            except queue.Empty:
                self.fail("receiver did not start")
            reader.join(timeout=1)
            self.assertTrue(ready.startswith("listening on 127.0.0.1:"), ready)
            port = int(ready.rsplit(":", 1)[1])
            with socket.create_connection(("127.0.0.1", port), timeout=3) as sock:
                for packet in packets:
                    sock.sendall(packet)
            stdout, stderr = process.communicate(timeout=3)
            with output.open(newline="") as stream:
                rows = list(csv.DictReader(stream))
            summary = json.loads(stdout.splitlines()[-1])
            return process.returncode, rows, summary, stderr
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()

    def packet(self, frame_id):
        jpeg = b"camera-jpeg-payload"
        metadata = json.dumps({"frame_id": frame_id, "timestamp_ms": 123456,
                               "jpeg_size": len(jpeg), "detections": []}).encode()
        return struct.pack("!I", len(metadata)) + metadata + jpeg

    def test_records_complete_frames_and_frame_id_gaps(self):
        packets = [self.packet(i) for i in [10, 11, 14]]
        with tempfile.TemporaryDirectory() as directory:
            code, rows, summary, stderr = self.collect(directory, packets)
        self.assertEqual(code, 0, stderr)
        self.assertEqual([int(row["frame_id"]) for row in rows], [10, 11, 14])
        self.assertEqual([row["frame_id_gap"] for row in rows], ["", "0", "2"])
        self.assertEqual(rows[0]["interval_ms"], "")
        self.assertTrue(all(float(row["interval_ms"]) >= 0 for row in rows[1:]))
        self.assertEqual(int(rows[0]["sent_unix_ms"]), 123456)
        self.assertEqual(summary["frames"], 3)
        self.assertEqual(summary["wire_bytes"], sum(map(len, packets)))
        self.assertEqual(summary["frame_id_gaps"], 2)
        self.assertGreater(summary["fps"], 0)
        self.assertGreater(summary["bitrate_kbps"], 0)
        self.assertGreaterEqual(summary["interval_p95_ms"], summary["interval_p50_ms"])
        self.assertFalse(summary["incomplete_frame"])

    def test_truncated_frame_is_not_counted(self):
        # Exercise cuts in the length, JSON, and JPEG segments.
        for cut in [2, 8, len(self.packet(2)) - 3]:
            with self.subTest(cut=cut), tempfile.TemporaryDirectory() as directory:
                packets = [self.packet(1), self.packet(2)[:cut]]
                code, rows, summary, stderr = self.collect(directory, packets)
                self.assertEqual(code, 1)
                self.assertEqual(len(rows), 1)
                self.assertEqual(summary["frames"], 1)
                self.assertEqual(summary["wire_bytes"], len(packets[0]))
                self.assertTrue(summary["incomplete_frame"])
                self.assertIsNone(summary["interval_p95_ms"])

    def test_empty_connection_produces_zero_frame_summary(self):
        with tempfile.TemporaryDirectory() as directory:
            code, rows, summary, stderr = self.collect(directory, [])
        self.assertEqual(code, 0, stderr)
        self.assertEqual(rows, [])
        self.assertEqual(summary["frames"], 0)
        self.assertEqual(summary["fps"], 0)
        self.assertFalse(summary["incomplete_frame"])

    def test_existing_measurement_is_not_overwritten(self):
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory) / "frames.csv"
            output.write_text("previous measurement")
            process = subprocess.run(
                [sys.executable, str(ROOT / "web/tcp_stats_receiver.py"),
                 "--port", "0", "--csv", str(output)],
                capture_output=True, text=True, timeout=3,
            )
            self.assertNotEqual(process.returncode, 0)
            self.assertEqual(output.read_text(), "previous measurement")


if __name__ == "__main__":
    unittest.main()
