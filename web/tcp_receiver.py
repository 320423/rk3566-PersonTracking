#!/usr/bin/env python3
import argparse
import json
import socket
import struct
import time

import cv2
import numpy as np


def recv_exact(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            return None
        data.extend(chunk)
    return bytes(data)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=5000)
    parser.add_argument("--no-display", action="store_true")
    args = parser.parse_args()

    with socket.create_server((args.bind, args.port)) as server:
        print(f"listening on {args.bind}:{args.port}", flush=True)
        sock, address = server.accept()
        print(f"connected: {address}", flush=True)
        with sock:
            last_report = time.monotonic()
            frames = 0
            bytes_received = 0
            while True:
                raw_size = recv_exact(sock, 4)
                if raw_size is None:
                    break
                metadata_size = struct.unpack("!I", raw_size)[0]
                metadata = json.loads(recv_exact(sock, metadata_size))
                jpeg = recv_exact(sock, metadata["jpeg_size"])
                image = cv2.imdecode(np.frombuffer(jpeg, dtype=np.uint8), cv2.IMREAD_COLOR)
                if image is None:
                    continue
                for detection in metadata["detections"]:
                    x, y = detection["x"], detection["y"]
                    w, h = detection["w"], detection["h"]
                    cv2.rectangle(image, (x, y), (x + w, y + h), (0, 255, 0), 2)
                    cv2.putText(image, f'{detection["class_id"]} {detection["score"]:.2f}',
                                (x, max(18, y - 5)), cv2.FONT_HERSHEY_SIMPLEX,
                                0.5, (0, 255, 0), 1)
                frames += 1
                bytes_received += len(jpeg) + metadata_size + 4
                now = time.monotonic()
                if now - last_report >= 1:
                    elapsed = now - last_report
                    age_ms = time.time() * 1000 - metadata["timestamp_ms"]
                    print(f'frame={metadata["frame_id"]} fps={frames / elapsed:.2f} '
                          f'latency={age_ms:.1f}ms bitrate={bytes_received * 8 / elapsed / 1000:.1f}kbps',
                          flush=True)
                    frames = 0
                    bytes_received = 0
                    last_report = now
                if not args.no_display:
                    cv2.imshow("WEVST TCP receiver", image)
                if not args.no_display and cv2.waitKey(1) & 0xFF == ord("q"):
                    break
    cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
