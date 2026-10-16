#!/bin/sh

cd "$(dirname "$0")" || exit 1
exec sudo env DISPLAY=:0 XAUTHORITY=/var/run/lightdm/root/:0 \
  rknn-run ./camera_detect \
  /home/cat/yolov5s-official-int8-rknn15.rknn \
  coco_80_labels_list.txt \
  10.234.44.38 5000
