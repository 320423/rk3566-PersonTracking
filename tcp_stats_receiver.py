import json
import socket
import struct
import time

server = socket.create_server(("0.0.0.0", 5000))
print("listening on 0.0.0.0:5000", flush=True)
sock, address = server.accept()
print(f"connected: {address}", flush=True)

def recv_exact(size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            return None
        data.extend(chunk)
    return bytes(data)

frames = 0
bytes_received = 0
started = time.monotonic()
while True:
    raw_size = recv_exact(4)
    if raw_size is None:
        break
    metadata_size = struct.unpack("!I", raw_size)[0]
    metadata = json.loads(recv_exact(metadata_size))
    jpeg = recv_exact(metadata["jpeg_size"])
    frames += 1
    bytes_received += metadata_size + len(jpeg) + 4
    elapsed = time.monotonic() - started
    if frames % 5 == 0:
        print(f"frame={metadata['frame_id']} detections={len(metadata['detections'])} "
              f"fps={frames / elapsed:.2f} bitrate={bytes_received * 8 / elapsed / 1000:.1f}kbps",
              flush=True)
