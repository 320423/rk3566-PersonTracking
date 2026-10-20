#!/usr/bin/env python3
import argparse
import json
import socket
import struct
import threading
import time
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import cv2
import numpy as np

LABELS = (Path(__file__).resolve().parent / "models" / "coco_80_labels_list.txt").read_text().splitlines()

PAGE = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>WEVST Edge Vision Monitor</title>
<style>
:root{color-scheme:dark;font-family:system-ui,sans-serif}body{margin:0;background:#101418;color:#e8edf2}
header{padding:14px 22px;border-bottom:1px solid #2b333b}main{max-width:1100px;margin:18px auto;padding:0 16px}
.layout{display:grid;grid-template-columns:1fr 270px;gap:16px}.panel{background:#171d22;border:1px solid #2b333b;border-radius:6px;padding:12px}
canvas{display:block;width:100%;background:#000;border-radius:4px}h1{margin:0;font-size:18px;font-weight:600}
h2{margin:0 0 12px;font-size:14px;color:#9eabb7}dl{display:grid;grid-template-columns:1fr auto;gap:10px 12px;margin:0}
dt{color:#9eabb7}dd{margin:0;font-variant-numeric:tabular-nums}.targets{margin-top:18px;color:#b9e7c0;line-height:1.7}.offline{color:#f0a6a6}
@media(max-width:700px){.layout{grid-template-columns:1fr}}
</style></head><body><header><h1>WEVST 边缘视觉传输监控</h1></header><main><div class="layout">
<section class="panel"><canvas id="video" width="640" height="480" aria-label="远端视频流"></canvas></section><aside class="panel"><h2>实时指标</h2>
<dl><dt>连接</dt><dd id="connected">等待</dd><dt>帧号</dt><dd id="frame">-</dd><dt>接收 FPS</dt><dd id="fps">-</dd>
<dt>端到端延迟</dt><dd id="latency">-</dd><dt>码率</dt><dd id="bitrate">-</dd><dt>检测数量</dt><dd id="count">-</dd></dl>
<div class="targets" id="targets">等待板卡连接</div></aside></div></main>
<script>
const labels=__LABELS__;
const video=document.getElementById('video'),ctx=video.getContext('2d');
let displayedFrame=null;
async function renderFrame(){try{
const response=await fetch('/api/frame',{cache:'no-store'});
if(response.status===200){
const metadata=JSON.parse(response.headers.get('X-Frame-Metadata'));
const blob=await response.blob();
if(metadata.frame_id!==displayedFrame){
const image=await createImageBitmap(blob);
try{
video.width=image.width;video.height=image.height;
ctx.drawImage(image,0,0);
ctx.strokeStyle='#00ff00';ctx.fillStyle='#00ff00';ctx.lineWidth=2;ctx.font='16px sans-serif';
for(const box of metadata.detections){
ctx.strokeRect(box.x,box.y,box.w,box.h);
const text=(labels[box.class_id]??box.class_id)+' '+(box.score*100).toFixed(1)+'%';
ctx.fillText(text,Math.max(0,box.x),Math.max(16,box.y-4));
}
displayedFrame=metadata.frame_id;
}finally{image.close();}
}
}
}catch(_){}finally{setTimeout(renderFrame,50);}}
renderFrame();
async function refresh(){try{const d=await(await fetch('/api/status')).json();
for(const [id,value] of Object.entries({connected:d.connected?'已连接':'等待',frame:d.frame_id??'-',
fps:d.fps?d.fps.toFixed(2):'-',latency:d.latency_ms?d.latency_ms.toFixed(1)+' ms':'-',
bitrate:d.bitrate_kbps?d.bitrate_kbps.toFixed(1)+' kbps':'-',count:d.detection_count??d.targets.length}))
document.getElementById(id).textContent=value;
document.getElementById('connected').className=d.connected?'':'offline';
document.getElementById('targets').textContent=d.targets.length?d.targets.map(x=>x.class_id+' ('+(x.score*100).toFixed(1)+'%)').join('  '):(d.connected?'当前帧没有检测目标':'等待板卡连接');
}catch(_){}}
setInterval(refresh,500);refresh();
</script></body></html>"""

class State:
    def __init__(self):
        self.lock=threading.Lock(); self.jpeg=None; self.connected=False
        self.frame_id=None; self.targets=[]; self.fps=0.0; self.bitrate_kbps=0.0; self.latency_ms=0.0
    def status(self):
        with self.lock:
            return {"connected":self.connected,"frame_id":self.frame_id,"targets":self.targets,
                    "detection_count":len(self.targets),"fps":self.fps,
                    "bitrate_kbps":self.bitrate_kbps,"latency_ms":self.latency_ms}

state=State()

def recv_exact(sock,size):
    data=bytearray()
    while len(data)<size:
        chunk=sock.recv(size-len(data))
        if not chunk:return None
        data.extend(chunk)
    return bytes(data)

def receive_loop(port):
    server=socket.create_server(("0.0.0.0",port),reuse_port=False)
    print(f"TCP receiver listening on 0.0.0.0:{port}",flush=True)
    while True:
        sock,address=server.accept(); print(f"board connected: {address}",flush=True)
        started=time.monotonic(); frames=0; received=0
        with state.lock: state.connected=True
        try:
            with sock:
                while True:
                    raw=recv_exact(sock,4)
                    if raw is None:break
                    metadata_size=struct.unpack("!I",raw)[0]
                    metadata=json.loads(recv_exact(sock,metadata_size))
                    jpeg=recv_exact(sock,metadata["jpeg_size"])
                    image=cv2.imdecode(np.frombuffer(jpeg,dtype=np.uint8),cv2.IMREAD_COLOR)
                    if image is None:continue
                    frames+=1; received+=metadata_size+len(jpeg)+4; elapsed=max(time.monotonic()-started,1e-6)
                    with state.lock:
                        state.jpeg=jpeg; state.frame_id=metadata["frame_id"]; state.targets=metadata["detections"]
                        state.fps=frames/elapsed; state.bitrate_kbps=received*8/elapsed/1000
                        state.latency_ms=time.time()*1000-metadata["timestamp_ms"]
        finally:
            with state.lock: state.connected=False

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path=="/":
            body=PAGE.replace("__LABELS__",json.dumps(LABELS)).encode(); self.send_response(200); self.send_header("Content-Type","text/html; charset=utf-8")
            self.send_header("Content-Length",str(len(body))); self.end_headers(); self.wfile.write(body)
        elif self.path=="/api/status":
            body=json.dumps(state.status(),ensure_ascii=False).encode(); self.send_response(200)
            self.send_header("Content-Type","application/json"); self.send_header("Cache-Control","no-store")
            self.send_header("Content-Length",str(len(body))); self.end_headers(); self.wfile.write(body)
        elif self.path=="/api/frame":
            # 图像和检测框在同一把锁下取快照，浏览器按同一响应绘制。
            with state.lock:
                jpeg=state.jpeg
                metadata={"frame_id":state.frame_id,"detections":state.targets}
            self.send_response(200 if jpeg else 204)
            self.send_header("Cache-Control","no-store")
            if jpeg:
                self.send_header("Content-Type","image/jpeg")
                self.send_header("X-Frame-Metadata",json.dumps(metadata))
                self.send_header("Content-Length",str(len(jpeg)))
            self.end_headers()
            if jpeg:self.wfile.write(jpeg)
        elif self.path=="/video.mjpg":
            self.send_response(200); self.send_header("Content-Type","multipart/x-mixed-replace; boundary=frame"); self.end_headers()
            try:
                while True:
                    with state.lock: jpeg=state.jpeg
                    if jpeg:
                        self.wfile.write(b"--frame\r\nContent-Type: image/jpeg\r\n\r\n"+jpeg+b"\r\n"); self.wfile.flush()
                    time.sleep(0.05)
            except (BrokenPipeError,ConnectionResetError):pass
        else:self.send_error(404)
    def log_message(self,*_):pass

def main():
    parser=argparse.ArgumentParser(); parser.add_argument("--port",type=int,default=5000); parser.add_argument("--web-port",type=int,default=8080)
    args=parser.parse_args(); threading.Thread(target=receive_loop,args=(args.port,),daemon=True).start()
    print(f"web monitor: http://127.0.0.1:{args.web_port}",flush=True)
    ThreadingHTTPServer(("0.0.0.0",args.web_port),Handler).serve_forever()

if __name__=="__main__":main()
