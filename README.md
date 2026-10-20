# WEVST 开发工作区

本目录 `/home/rong_yuhang/lubancat/WEVST` 是项目的开发工作区。Windows 上原工程目录暂时保留作迁移前备份，后续源码修改应在这里进行，并在 VS Code 中使用 Remote - WSL 打开本目录。

## 目录内容

- `src/main.cpp`：板端程序入口，负责流程控制和 HDMI 显示。
- `src/` 中的其他 `.cpp` 与 `include/` 中同名 `.h`：摄像头采集、RKNN 检测和 TCP 帧发送；`include/detection.h` 保存检测结果类型。
- `Makefile`、`include/rknn_api.h`：板端构建文件和 RKNN 头文件；`tests/`：模块及协议检查。
- `web_receiver.py`、`tcp_receiver.py`、`tcp_stats_receiver.py`、`requirements.txt`：接收端程序及 Python 依赖。
- `models/`、`official/`、`board/`：模型与测试素材、官方参考代码、板端配置文件。
- 根目录中的项目章程、技术方案和测试说明：项目文档。

## 开发与部署

VS Code 中按 `Ctrl+Shift+B` 可运行 C++ 语法检查。它只检查代码，不会生成板端程序：WSL 是 x86_64 环境，没有鲁班猫所需的 ARM RKNN 运行库。

修改板端代码后，从 WSL 上传到板卡，再在板卡编译：

```bash
scp -r src include Makefile cat@lubancat:/home/cat/yolo-demo/
```

```bash
cd /home/cat/yolo-demo
make -B camera_detect
./run_detect.sh
```

`run_detect.sh` 使用板卡上的 `/home/cat/yolov5s-official-int8-rknn15.rknn` 和接收端地址 `10.234.44.38:5000`；网络不可用时板端检测仍可运行。修改板卡摄像头或网络环境时，应先检查脚本中的路径与地址。

接收端的 `requirements.txt` 原本用于 Python 3.11；本机 WSL 默认是 Python 3.12，因此不要直接复用 Windows 的 `.venv`。需要在 WSL 运行接收端时，先准备兼容的 Python 3.11 环境。
