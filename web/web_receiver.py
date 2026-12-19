#!/usr/bin/env python3
import argparse
import json
import socketserver
import struct
import threading
import time
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import cv2
import numpy as np

LABELS = (Path(__file__).resolve().parents[1] / "models" / "coco_80_labels_list.txt").read_text().splitlines()

PAGE = """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>WEVST Edge Vision Monitor</title>
<style>
:root{color-scheme:dark;font-family:system-ui,sans-serif}body{margin:0;background:#101418;color:#e8edf2}
header{padding:14px 22px;border-bottom:1px solid #2b333b}main{max-width:1100px;margin:18px auto;padding:0 16px}
.layout{display:grid;grid-template-columns:1fr 270px;gap:16px}.panel{background:#171d22;border:1px solid #2b333b;border-radius:6px;padding:12px}
canvas{display:block;width:100%;background:#000;border-radius:4px}h1{margin:0;font-size:18px;font-weight:600}
h2{margin:0 0 12px;font-size:14px;color:#9eabb7}dl{display:grid;grid-template-columns:1fr auto;gap:10px 12px;margin:0}
dt{color:#9eabb7}dd{margin:0;font-variant-numeric:tabular-nums}.targets{margin-top:18px;color:#b9e7c0;line-height:1.7;white-space:pre-line;font-size:15px}.offline{color:#f0a6a6}
.prediction{color:#ffb454}
.viewport{position:relative;overflow:hidden;border-radius:4px;user-select:none}
.viewport.editing{cursor:crosshair;touch-action:none}
.zone{position:absolute;pointer-events:none;box-sizing:border-box;border:2px dashed #45d7cd}
#draft{border-color:white;background:#45d7cd29}
.alerting #zone{border:4px solid #ff5159}
#alarmBanner{position:absolute;top:10px;left:10px;padding:6px 12px;border-radius:4px;background:#136961;
  pointer-events:none;font-size:15px;font-weight:600;color:white}
.alerting #alarmBanner{background:#bd2534}
.alarm{margin-bottom:16px;padding-bottom:16px;border-bottom:1px solid #323e47}
.alarmHead{display:flex;align-items:center;justify-content:space-between;gap:8px;font-weight:600}
button{cursor:pointer;border:1px solid #40515a;background:#222e36;color:#e8edf2;border-radius:6px;padding:7px 10px;font:inherit}
button:hover:enabled{border-color:#77e5d9}button:disabled{opacity:.55;cursor:default}
#alarmToggle{display:flex;align-items:center;gap:8px;border:none;background:none;padding:6px 0;font-size:14px}
#alarmToggle::after{content:"";box-sizing:border-box;width:38px;height:22px;border-radius:12px;
  background:radial-gradient(circle at 11px 11px,white 7px,transparent 8px),#4c5962}
#alarmToggle[aria-checked=true]::after{background:radial-gradient(circle at 27px 11px,white 7px,transparent 8px),#148878}
.alerting .alarmHead{color:#ff8187}
.zoneActions{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:10px;font-size:14px}
#alarmHint{color:#adbdc7;font-size:13px;line-height:1.5;margin-top:8px}
#alarmHint:empty{display:none}
@media(max-width:700px){.layout{grid-template-columns:1fr}}
</style></head><body><header><h1>WEVST 边缘视觉传输监控</h1></header><main><div class="layout">
<section class="panel"><div class="viewport" id="viewport">
<canvas id="video" width="640" height="480" aria-label="远端视频流"></canvas>
<div class="zone" id="zone" hidden></div><div class="zone" id="draft" hidden></div>
<div id="alarmBanner" role="alert" hidden></div></div></section>
<aside class="panel"><div class="alarm">
<div class="alarmHead">入侵警报<button id="alarmToggle" role="switch" aria-label="入侵警报" aria-checked="false" disabled>未连接</button></div>
<div class="zoneActions"><button id="alarmEdit" disabled>划定区域</button>
<button id="alarmClear" title="清除已保存的警戒区并关闭入侵警报" disabled>清除区域</button></div>
<div id="alarmHint" role="status"></div>
</div><h2>实时指标</h2>
<dl><dt>连接</dt><dd id="connected">等待</dd><dt>帧号</dt><dd id="frame">-</dd><dt>接收 FPS</dt><dd id="fps">-</dd>
<dt>端到端延迟</dt><dd id="latency">-</dd><dt>码率</dt><dd id="bitrate">-</dd><dt>重点目标数</dt><dd id="count">-</dd></dl>
<div class="targets" id="targets">等待板卡连接</div></aside></div></main>
<script>
const labels=__LABELS__;
const zhNames={
  person:'人', bicycle:'自行车', car:'汽车', motorcycle:'摩托车', airplane:'飞机',
  bus:'公交车', train:'火车', truck:'卡车', boat:'船', 'traffic light':'交通信号灯',
  'fire hydrant':'消防栓', 'stop sign':'停车标志', 'parking meter':'停车计时器', bench:'长椅',
  bird:'鸟', cat:'猫', dog:'狗', horse:'马', sheep:'绵羊', cow:'牛', elephant:'大象',
  bear:'熊', zebra:'斑马', giraffe:'长颈鹿', backpack:'背包', umbrella:'雨伞',
  handbag:'手提包', tie:'领带', suitcase:'行李箱', frisbee:'飞盘', skis:'双板滑雪板',
  snowboard:'单板滑雪板', 'sports ball':'运动球', kite:'风筝', 'baseball bat':'棒球棒',
  'baseball glove':'棒球手套', skateboard:'滑板', surfboard:'冲浪板', 'tennis racket':'网球拍',
  bottle:'瓶子', 'wine glass':'葡萄酒杯', cup:'杯子', fork:'叉子', knife:'刀', spoon:'勺子',
  bowl:'碗', banana:'香蕉', apple:'苹果', sandwich:'三明治', orange:'橙子', broccoli:'西兰花',
  carrot:'胡萝卜', 'hot dog':'热狗', pizza:'披萨', donut:'甜甜圈', cake:'蛋糕', chair:'椅子',
  couch:'沙发', 'potted plant':'盆栽', bed:'床', 'dining table':'餐桌', toilet:'马桶',
  tv:'电视', laptop:'笔记本电脑', mouse:'鼠标', remote:'遥控器', keyboard:'键盘',
  'cell phone':'手机', microwave:'微波炉', oven:'烤箱', toaster:'烤面包机', sink:'水槽',
  refrigerator:'冰箱', book:'书', clock:'时钟', vase:'花瓶', scissors:'剪刀',
  'teddy bear':'泰迪熊', 'hair drier':'吹风机', toothbrush:'牙刷'
};
const targetLabels=labels.map(name=>(zhNames[name]??'未知类别')+' '+name);
// 右侧按此顺序显示重点类别，左侧视频保留全部检测框。
const sidebarClasses=['person','knife','scissors','bicycle','motorcycle','car','bus','truck'];
const sidebarRank=target=>sidebarClasses.indexOf(labels[target.class_id]);
const video=document.getElementById('video'),ctx=video.getContext('2d');
const targetList=document.getElementById('targets');
const viewport=document.getElementById('viewport'),zone=document.getElementById('zone');
const draft=document.getElementById('draft'),banner=document.getElementById('alarmBanner');
const toggle=document.getElementById('alarmToggle'),edit=document.getElementById('alarmEdit');
const clearZone=document.getElementById('alarmClear');
const hint=document.getElementById('alarmHint');
const local=['localhost','127.0.0.1'].includes(location.hostname);
let alarm=null,editing=false,drag=null,pending=null,notice='',lastFrameAt=0,previewTimer=null;
function place(element, [l,t,r,b]){
  Object.assign(element.style,{left:l/10+'%',top:t/10+'%',width:(r-l)/10+'%',height:(b-t)/10+'%'});
}
function renderAlarm(){
  const enabled=Boolean(alarm?.enabled),active=enabled&&alarm.active;
  const hasZone=Boolean(alarm?.zone.some(value=>value!==0));
  document.body.classList.toggle('alerting',active);
  viewport.classList.toggle('editing',editing);
  edit.disabled=!local||!alarm||Boolean(pending);
  toggle.disabled=edit.disabled||!hasZone;
  clearZone.disabled=toggle.disabled||editing;
  toggle.setAttribute('aria-checked',String(enabled));
  toggle.textContent=pending?'设置中…':!alarm?'不可用':!hasZone?'未划区':enabled?'已开启':'已关闭';
  edit.textContent=editing?'取消划区':'划定区域';
  zone.hidden=!hasZone||(!enabled&&!editing&&!previewTimer);
  if(!zone.hidden)place(zone,alarm.zone);
  draft.hidden=!drag;
  banner.hidden=!active&&!editing;
  banner.textContent=[active?'入侵警报':'',editing?'拖动划定警戒区':''].filter(Boolean).join(' · ');
  hint.textContent=notice||(!local?'仅接收电脑本机可修改':editing?'松开即保存，宽高至少为画面的 5%':
    alarm&&!hasZone?(previewTimer?'警戒区已清除，警报已关闭':'请先划定区域，再开启警报'):
    previewTimer?(enabled?'警戒区已更新':'警戒区已更新，警报已关闭'):
    enabled?'按人员框底边中点判断入区':'');
}
function syncAlarm(next,message=''){
  if(!next||alarm?.revision!==next.revision){
    clearTimeout(previewTimer);previewTimer=null;
    if(next&&alarm&&String(next.zone)!==String(alarm.zone))
      previewTimer=setTimeout(()=>{previewTimer=null;renderAlarm();},2500);
    if(next&&pending&&(pending.enabled!==next.enabled||String(pending.zone)!==String(next.zone)))
      message='设置已在另一端更改，请重试';
    pending=null;editing=false;drag=null;notice=message;
  }else if(alarm.active===next.active)return;
  alarm=next;
  renderAlarm();
}
async function submitAlarm(enabled,rect){
  if(!alarm||pending||!local)return;
  editing=false;drag=null;notice='';
  if(enabled===alarm.enabled&&String(rect)===String(alarm.zone)){renderAlarm();return;}
  const request={revision:alarm.revision,enabled,zone:rect};
  pending=request;renderAlarm();
  function failed(){
    if(pending!==request)return;
    pending=null;notice='板卡未确认设置，请重试';renderAlarm();
  }
  setTimeout(failed,3500);
  try{
    const response=await fetch('/api/alarm',{method:'POST',headers:{'Content-Type':'application/json'},
      body:JSON.stringify(request),signal:AbortSignal.timeout(3000)});
    if(!response.ok)failed();
  }catch(_){failed();}
}
toggle.onclick=()=>submitAlarm(!alarm.enabled,alarm.zone);
clearZone.onclick=()=>submitAlarm(false,[0,0,0,0]);
edit.onclick=()=>{editing=!editing;drag=null;notice='';renderAlarm();};
function point(event){
  const box=video.getBoundingClientRect();
  const norm=n=>Math.max(0,Math.min(1000,Math.round(n*1000)));
  return [norm((event.clientX-box.left)/box.width),norm((event.clientY-box.top)/box.height)];
}
function rectangle(event){
  const [x,y]=point(event),[a,b]=drag.start;
  return [Math.min(x,a),Math.min(y,b),Math.max(x,a),Math.max(y,b)];
}
viewport.onpointerdown=event=>{
  if(!editing||drag||event.button!==0)return;
  viewport.setPointerCapture(event.pointerId);
  drag={id:event.pointerId,start:point(event)};
  place(draft,rectangle(event));draft.hidden=false;
};
viewport.onpointermove=event=>{
  if(drag?.id===event.pointerId)place(draft,rectangle(event));
};
viewport.onpointerup=event=>{
  if(drag?.id!==event.pointerId)return;
  const rect=rectangle(event);drag=null;
  if(rect[2]-rect[0]<50||rect[3]-rect[1]<50){
    notice='区域过小，请重新拖动';renderAlarm();return;
  }
  submitAlarm(alarm.enabled,rect);
};
viewport.onpointercancel=()=>{drag=null;renderAlarm();};
document.addEventListener('keydown',event=>{
  if(editing&&event.key==='Escape')edit.click();
});
renderAlarm();
// 实测和预测共用同一帧的图像、编号和列表。预测没有本帧分数。
function drawTargets(metadata){
  const targets=metadata.detections.map(box=>({...box,predicted:false}));
  for(const box of metadata.person_predictions??[]){
    targets.push({...box,class_id:0,predicted:true});
  }
  ctx.lineWidth=2;ctx.font='16px sans-serif';
  for(const box of targets){
    const id=box.track_id?' #'+box.track_id:'';
    const detail=box.predicted?'预测':(box.score*100).toFixed(1)+'%';
    const title=(labels[box.class_id]??box.class_id)+id+' '+detail;
    ctx.strokeStyle=ctx.fillStyle=box.predicted?'#ffb454':'#00ff00';
    ctx.setLineDash(box.predicted?[7,4]:[]);
    ctx.strokeRect(box.x,box.y,box.w,box.h);
    if(metadata.alarm?.enabled&&!box.predicted&&box.class_id===0&&box.track_id){
      const left=Math.max(0,box.x),right=Math.min(video.width,box.x+box.w);
      const bottom=Math.min(video.height,box.y+box.h)-1;
      ctx.save();ctx.fillStyle='#45d7cd';ctx.beginPath();
      ctx.arc(Math.floor((left+right)/2),bottom,3.5,0,Math.PI*2);ctx.fill();ctx.restore();
    }
    const x=Math.max(0,Math.min(box.x,video.width-ctx.measureText(title).width));
    ctx.fillText(title,x,Math.max(16,Math.min(box.y-4,video.height-4)));
    box.row=targetLabels[box.class_id]+id+' ('+detail+')';
  }
  const focus=targets.filter(t=>sidebarRank(t)>=0)
    .sort((a,b)=>sidebarRank(a)-sidebarRank(b)||(a.track_id??Infinity)-(b.track_id??Infinity));
  document.getElementById('frame').textContent=metadata.frame_id;
  document.getElementById('count').textContent=focus.length;
  targetList.textContent=focus.length?'':'当前帧未检测到重点目标';
  for(const box of focus){
    const row=document.createElement('div');
    if(box.predicted)row.className='prediction';
    row.textContent=box.row;
    targetList.appendChild(row);
  }
}
let displayedFrame=null;
async function renderFrame(){try{
const response=await fetch('/api/frame',{cache:'no-store'});
if(response.status===204 && displayedFrame!==null){
  ctx.clearRect(0,0,video.width,video.height);
  document.getElementById('frame').textContent='-';
  document.getElementById('count').textContent='-';
  targetList.textContent='等待板卡连接';
  syncAlarm(null);
  displayedFrame=null;
}
if(response.status===200){
const metadata=JSON.parse(response.headers.get('X-Frame-Metadata'));
const blob=await response.blob();
if(metadata.frame_id!==displayedFrame){
const image=await createImageBitmap(blob);
try{
video.width=image.width;video.height=image.height;
ctx.drawImage(image,0,0);
drawTargets(metadata);
lastFrameAt=performance.now();
syncAlarm(metadata.alarm??null,metadata.alarm?'':'当前板端不支持警报');
displayedFrame=metadata.frame_id;
}finally{image.close();}
}
}
}catch(_){}finally{setTimeout(renderFrame,50);}}
renderFrame();
setInterval(()=>{
  if(alarm&&performance.now()-lastFrameAt>3000)syncAlarm(null,'画面中断，警报状态未知');
},500);
async function refresh(){try{const d=await(await fetch('/api/status')).json();
for(const [id,value] of Object.entries({connected:d.connected?'已连接':'等待',
fps:d.fps?d.fps.toFixed(2):'-',latency:d.latency_ms?d.latency_ms.toFixed(1)+' ms':'-',
bitrate:d.bitrate_kbps?d.bitrate_kbps.toFixed(1)+' kbps':'-'}))
document.getElementById(id).textContent=value;
document.getElementById('connected').className=d.connected?'':'offline';
}catch(_){}}
setInterval(refresh,500);refresh();
</script></body></html>"""

def valid_config(config):
    if not isinstance(config, dict) or type(config.get("enabled")) is not bool:
        return False
    rev, zone = config.get("revision"), config.get("zone")
    if type(rev) is not int or not 0 <= rev <= 0xffffffff:
        return False
    if not isinstance(zone, list) or len(zone) != 4:
        return False
    if any(type(x) is not int or not 0 <= x <= 1000 for x in zone):
        return False
    if zone == [0, 0, 0, 0]:
        return not config["enabled"]
    return zone[2] - zone[0] >= 50 and zone[3] - zone[1] >= 50


class State:
    def __init__(self):
        self.lock=threading.Lock()
        self.disconnect()

    def disconnect(self):
        with self.lock:
            self.jpeg=None; self.connected=False
            self.person_predictions=[]
            self.alarm = self.pending = None
            self.last_frame = 0
            self.frame_id=None; self.targets=[]; self.fps=0.0; self.bitrate_kbps=0.0; self.latency_ms=0.0

    def status(self):
        with self.lock:
            return {"connected":self.connected,"frame_id":self.frame_id,"targets":self.targets,
                    "person_predictions":self.person_predictions,"alarm":self.alarm,
                    "detection_count":len(self.targets),"fps":self.fps,
                    "bitrate_kbps":self.bitrate_kbps,"latency_ms":self.latency_ms}

    def request_alarm(self, request):
        if not valid_config(request):
            return 400
        with self.lock:
            now = time.monotonic()
            if not self.connected or self.alarm is None or now - self.last_frame > 3:
                return 503
            if request["revision"] != self.alarm["revision"] or (self.pending and now < self.pending[1]):
                return 409
            self.pending = (request, now + 3)
            return 202

    def accept_alarm(self, alarm):
        # 与 JPEG 一起在锁内更新，只有板端回报的状态才显示为已生效。
        self.last_frame = time.monotonic()
        self.alarm = alarm if valid_config(alarm) and type(alarm.get("active")) is bool else None
        if self.pending is None:
            return None
        request, deadline = self.pending
        self.pending = None
        if self.alarm is None or self.last_frame >= deadline or request["revision"] != alarm["revision"]:
            return None
        return struct.pack("!4s6I", b"WVA1", request["revision"], request["enabled"], *request["zone"])

state=State()

def recv_exact(sock,size,allow_eof=False):
    data=bytearray()
    while len(data)<size:
        chunk=sock.recv(size-len(data))
        if not chunk:
            if allow_eof and not data:
                return None
            raise EOFError("connection closed during a frame")
        data.extend(chunk)
    return bytes(data)

class BoardHandler(socketserver.BaseRequestHandler):
    def handle(self):
        # 单个连接出错时只结束本次接收，监听端口继续等待板卡。
        sock=self.request
        sock.settimeout(15)
        print(f"board connected: {self.client_address}",flush=True)
        started=time.monotonic(); frames=0; received=0
        with state.lock: state.connected=True
        try:
            while True:
                raw=recv_exact(sock,4,allow_eof=True)
                if raw is None:break
                metadata_size=struct.unpack("!I",raw)[0]
                metadata=json.loads(recv_exact(sock,metadata_size))
                jpeg=recv_exact(sock,metadata["jpeg_size"])
                image=cv2.imdecode(np.frombuffer(jpeg,dtype=np.uint8),cv2.IMREAD_COLOR)
                if image is None:continue
                frames+=1; received+=metadata_size+len(jpeg)+4; elapsed=max(time.monotonic()-started,1e-6)
                with state.lock:
                    state.jpeg=jpeg; state.frame_id=metadata["frame_id"]; state.targets=metadata["detections"]
                    state.person_predictions=metadata.get("person_predictions", [])
                    command = state.accept_alarm(metadata.get("alarm"))
                    state.fps=frames/elapsed; state.bitrate_kbps=received*8/elapsed/1000
                    state.latency_ms=time.time()*1000-metadata["timestamp_ms"]
                if command:
                    sock.sendall(command)
        except (EOFError, OSError, ValueError, KeyError, TypeError, cv2.error) as error:
            print(f"board connection ended: {error}",flush=True)
        finally:
            state.disconnect()

class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        if self.path != "/api/alarm":
            return self.send_error(404)
        # 网页仍可远程查看，只有接收电脑上的本机页面可改变布防状态。
        host = self.headers.get("Host", "").lower()
        port = self.server.server_port
        if (self.client_address[0] != "127.0.0.1" or
                host not in (f"127.0.0.1:{port}", f"localhost:{port}") or
                self.headers.get("Origin") not in (None, "http://" + host)):
            return self.send_error(403)
        if self.headers.get_content_type() != "application/json":
            return self.send_error(415)
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 512:
                return self.send_error(400)
            request = json.loads(self.rfile.read(length))
        except ValueError:
            return self.send_error(400)
        self.send_response(state.request_alarm(request))
        self.send_header("Content-Length", "0")
        self.end_headers()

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
                if state.person_predictions:
                    metadata["person_predictions"]=state.person_predictions
                if state.alarm is not None:
                    metadata["alarm"]=state.alarm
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
    args=parser.parse_args()
    with socketserver.TCPServer(("0.0.0.0",args.port),BoardHandler) as receiver, \
            ThreadingHTTPServer(("0.0.0.0",args.web_port),Handler) as http:
        print(f"TCP receiver listening on 0.0.0.0:{args.port}",flush=True)
        threading.Thread(target=receiver.serve_forever,daemon=True).start()
        print(f"web monitor: http://127.0.0.1:{args.web_port}",flush=True)
        http.serve_forever()

if __name__=="__main__":main()
