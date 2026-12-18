import argparse
import csv
import json
import math
import socket
import statistics
import struct
import sys
import time


def recv_exact(sock, size, allow_eof=False):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            if allow_eof and not data:
                return None
            raise EOFError("connection closed during a frame")
        data.extend(chunk)
    return bytes(data)


def main():
    parser = argparse.ArgumentParser(description="Record one TCP connection; no image decoding.")
    parser.add_argument("--bind", default="0.0.0.0")
    parser.add_argument("--port", type=int, default=5000)
    parser.add_argument("--csv", required=True, help="new CSV file (existing files are preserved)")
    args = parser.parse_args()
    fields = ["frame_id", "recv_elapsed_ms", "recv_unix_ms", "sent_unix_ms",
              "wire_bytes", "jpeg_bytes", "detections", "interval_ms", "frame_id_gap"]
    frames = received = gaps = 0
    intervals = []
    previous_time = previous_id = None
    incomplete = False
    with open(args.csv, "x", newline="") as output, socket.create_server((args.bind, args.port)) as server:
        writer = csv.writer(output)
        writer.writerow(fields)
        print(f"listening on {args.bind}:{server.getsockname()[1]}", flush=True)
        sock, address = server.accept()
        print(f"connected: {address}", flush=True)
        started = time.monotonic()
        in_frame = False
        try:
            with sock:
                while True:
                    # A clean EOF is allowed only at the next frame boundary.
                    raw_size = recv_exact(sock, 4, allow_eof=True)
                    if raw_size is None:
                        break
                    in_frame = True
                    metadata_size = struct.unpack("!I", raw_size)[0]
                    metadata = json.loads(recv_exact(sock, metadata_size))
                    jpeg = recv_exact(sock, metadata["jpeg_size"])
                    now = time.monotonic()
                    recv_unix_ms = time.time_ns() // 1_000_000
                    frame_id = metadata["frame_id"]
                    interval = (now - previous_time) * 1000 if previous_time is not None else None
                    gap = max(0, frame_id - previous_id - 1) if previous_id is not None else None
                    size = 4 + metadata_size + len(jpeg)
                    writer.writerow([frame_id, (now - started) * 1000, recv_unix_ms,
                                     metadata["timestamp_ms"], size, len(jpeg),
                                     len(metadata["detections"]),
                                     interval if interval is not None else "",
                                     gap if gap is not None else ""])
                    output.flush()
                    frames += 1
                    received += size
                    gaps += gap or 0
                    if interval is not None:
                        intervals.append(interval)
                    previous_time, previous_id = now, frame_id
                    in_frame = False
                    if frames % 5 == 0:
                        elapsed = max(now - started, 1e-9)
                        print(f"frame={frame_id} fps={frames / elapsed:.2f} "
                              f"bitrate={received * 8 / elapsed / 1000:.1f}kbps", flush=True)
        except (EOFError, OSError, ValueError) as error:
            incomplete = True
            print(str(error), file=sys.stderr)
        except KeyboardInterrupt:
            incomplete = in_frame
        elapsed = max(time.monotonic() - started, 1e-9)
    ordered = sorted(intervals)
    print(json.dumps({
        "frames": frames, "wire_bytes": received, "duration_s": elapsed,
        "fps": frames / elapsed, "bitrate_kbps": received * 8 / elapsed / 1000,
        "frame_id_gaps": gaps, "incomplete_frame": incomplete,
        "interval_p50_ms": statistics.median(intervals) if intervals else None,
        "interval_p95_ms": ordered[math.ceil(0.95 * len(ordered)) - 1] if ordered else None,
    }), flush=True)
    return 1 if incomplete else 0


if __name__ == "__main__":
    sys.exit(main())
