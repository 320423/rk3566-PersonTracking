#!/bin/sh

cd "$(dirname "$0")" || exit 1
if [ "$(id -u)" -ne 0 ]; then
  exec sudo env RECEIVER_HOST="${RECEIVER_HOST:-10.234.44.38}" ./run_detect.sh
fi

# HDMI 使用 root 的 XFCE 会话。SSH 和桌面从同一个入口启动。
export DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0
export XDG_RUNTIME_DIR=/run/user/0 DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/0/bus

# 在设置摄像头和启动 RKNN 前互斥，进程结束时系统自动释放锁。
exec 9>"$XDG_RUNTIME_DIR/wevst-monitor.lock"
if ! flock -n 9; then
  exec gdbus emit --session --object-path /org/wevst/Monitor --signal org.wevst.Monitor.Show
fi
v4l2-ctl -d /dev/video9 --set-ctrl=sharpness=60 --get-ctrl=sharpness || exit 1
exec rknn-run ./main \
  /home/cat/yolov5s-official-int8-rknn15.rknn \
  coco_80_labels_list.txt \
  "${RECEIVER_HOST:-10.234.44.38}" 5001
