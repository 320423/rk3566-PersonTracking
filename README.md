# WEVST 开发工作区

本目录 `/home/rong_yuhang/lubancat/WEVST` 是项目的开发工作区。Windows 上原工程目录暂时保留作迁移前备份，后续源码修改应在这里进行，并在 VS Code 中使用 Remote - WSL 打开本目录。

## 目录内容

- `src/main.cpp`：板端程序入口，负责流程控制和 HDMI 显示。
- `src/dashboard.cpp`、`include/dashboard.h`：Qt 5 Widgets HDMI 控制台。
- `src/` 中的其他 `.cpp` 与 `include/` 中同名 `.h`：摄像头采集、RKNN 检测和 TCP 帧发送；`include/detection.h` 保存检测结果类型。
- `Makefile`、`include/rknn_api.h`：板端构建文件和 RKNN 头文件；`tests/`：模块及协议检查。
- `web/`：接收端程序；`requirements.txt`：Python 依赖。
- `Scrip/`：网页启动、板端启动和同步编译脚本。
- `models/`、`official/`、`board/`：模型与测试素材、官方参考代码、板端配置文件。
- 根目录中的项目章程、技术方案和测试说明：项目文档。

## 开发与部署

VS Code 中按 `Ctrl+Shift+B` 可运行 C++ 语法检查。它只检查代码，不会生成板端程序：WSL 是 x86_64 环境，没有鲁班猫所需的 ARM RKNN 运行库。

Qt 界面编译需要 `qtbase5-dev` 和 `pkg-config`；在板卡及进行 C++ 检查的 WSL 环境安装：

```bash
sudo apt-get install qtbase5-dev pkg-config dbus libglib2.0-bin
```

板卡使用 `fonts-noto-cjk` 显示中文。在 1024×600 的 HDMI 屏幕上，左侧将 640×480 画面等比放大至 768×576。右栏显示采集和连接状态、检测帧率、NPU 耗时、目标数量及各目标的类别和置信度。鼠标悬停在接收端状态或 NPU 耗时上，可分别查看接收地址和模型文件名。

在鲁班猫的 HDMI 桌面使用 **WEVST 监控** 图标。需要网页画面时，先在电脑启动接收服务。

- 首次双击图标启动监控。再次双击或再次执行板端 `./run_detect.sh` 会恢复原窗口。
- 点击 **返回桌面**、按 `Esc`、`Q` 或关闭窗口都会最小化界面。采集、检测和传输继续运行。
- 需要释放摄像头或重新编译时，打开窗口，点击 **停止监控** 并确认。

检测帧率与摄像头的 60 FPS 采集帧率不同。推理及 TCP 发送在工作线程执行，界面只取最新快照。返回桌面后，工作线程跳过 HDMI 预览的颜色转换和绘图，继续检测、发送原始 JPEG 和统计帧率。接收端断开后显示“本地运行”，保留现有不自动重连的行为。

INT8 输入在加载模型时根据量化参数生成 256 项查找表。每帧缩放后，直接按 RGB 顺序查表写入复用的输入缓冲区。日志中的 `pre` 计时从缩放开始，覆盖颜色转换和输入量化。旧版 `pre` 未计入量化耗时，不能直接比较两个版本的这个字段。

离屏界面验证（不会打开摄像头或运行模型）：

```bash
make test-dashboard
```

该命令使用独立的 D-Bus 会话，验证数据更新、图像比例、800×600 布局、返回桌面、恢复窗口、确认停止和错误状态，并生成 `/tmp/wevst-dashboard.png`、`/tmp/wevst-dashboard-small.png`。截图使用测试画面和测试指标，不代表实时检测结果。摄像头采集、检测模型、阈值和网页帧协议保持原有设置。摄像头等待支持停止通知；设备异常时释放采集后端仍取决于驱动返回，需在板端检查实际退出时延。

修改板端代码后，在 WSL 中运行一键同步编译脚本：

```bash
cd /home/rong_yuhang/lubancat/WEVST
./Scrip/sync_build.sh
```

脚本将 `src/`、`include/`、`Makefile` 和 `Scrip/run_detect.sh` 上传到 `cat@lubancat:/home/cat/myProject/WEVST/`，保留文件时间戳，然后在板卡执行 `make -j2 main`，显示编译进度条。首次构建会编译全部源文件，后续只重新编译受源码或头文件改动影响的文件；没有改动时直接跳过。进度按本次完成的编译及链接步骤更新，不代表剩余耗时。任何一步失败都会停止。若检测程序正在运行，先在界面选择 **停止监控** 后重试。

当前板卡的 XFCE 桌面由 root 登录，桌面入口已安装。重装相同系统后，可以在 WSL 项目目录执行以下命令恢复入口。脚本通过文件锁避免重复打开摄像头，并通过该桌面的 D-Bus 会话唤回窗口。

```bash
scp board/wevst-monitor.desktop board/wevst-monitor.svg cat@lubancat:/home/cat/myProject/WEVST/
ssh cat@lubancat 'sudo install -m 755 /home/cat/myProject/WEVST/wevst-monitor.desktop /root/Desktop/wevst-monitor.desktop'
```

编译成功后，手动启动板卡检测程序：

```bash
ssh -t cat@lubancat 'cd /home/cat/myProject/WEVST && ./run_detect.sh'
```

`Scrip/run_detect.sh` 使用板卡上的 `/home/cat/yolov5s-official-int8-rknn15.rknn` 和接收端地址 `10.234.44.38:5001`；网络不可用时板端检测仍可运行。修改板卡摄像头或网络环境时，应先检查脚本中的路径与地址。

通过 VPN 跨网连接时，可用 `RECEIVER_HOST=电脑VPN地址 ./run_detect.sh` 指定接收端，端口仍为 5001。两端组网、应用连接及异地验收步骤见 [异地访问说明](文档/异地访问.md)。

在 WSL 中运行 `./Scrip/start_web.sh` 可启动电脑端接收服务和网页，网页地址为 `http://127.0.0.1:8081/`。该脚本沿用 Windows 工程的 Python 3.11 环境；接收端依赖见 `requirements.txt`。

## TCP 传输基线测量

`web/tcp_stats_receiver.py` 按现有帧协议记录一次 TCP 连接，逐帧保存 CSV，连接结束或按 Ctrl+C 后输出 JSON 汇总。仅使用 Python 标准库，不解码图像。CSV 必须使用新文件名，已有文件不会被覆盖。

板卡启动脚本目前连接 Windows 地址 `10.234.44.38:5001`。先停止占用 5001 的网页接收器，在 WSL 工程目录运行以下命令，使用同一个 Windows Python 启动统计接收器，避免 WSL NAT 导致板卡无法直连：

```bash
cd /home/rong_yuhang/lubancat/WEVST
"/mnt/e/Linux开发/LuBanCat1/Project/弱网络边缘视觉语义传输系统/.venv-py311/Scripts/python.exe" -u \
  "$(wslpath -w "$PWD/web/tcp_stats_receiver.py")" --port 5001 \
  --csv 'E:/Linux开发/LuBanCat1/diagnostics/baseline-normal.csv' \
  | tee /tmp/baseline-normal.log
```

再使用正常启动命令运行板端程序，建议每个网络条件测量 60 秒，通过 **停止监控** 按钮结束板端。每轮必须先启动接收器，再重新启动板端；现有板端不会自动重连。测试期间 HDMI 显示正常，网页接收器暂停。恢复网页时重新启动网页服务及板端即可。

统计口径：

- CSV：完整帧的到达时间（单调时钟相对连接建立）、收发双方 Unix 时间戳、帧号、应用协议字节数、JPEG 字节数、目标数、完整帧到达间隔及帧号跳变数。
- JSON：从连接建立到退出的接收 FPS、应用层码率、帧间隔 P50/P95（P95 使用最近秩法）、完整帧数及是否遇到不完整帧。字节数只累计完整帧，不含 TCP/IP 头、重传和未完成帧的字节。
- 帧号跳变不等于网络丢包率。TCP 会重传，采集线程也可能覆盖尚未处理的画面；当前帧号由推理循环生成，不能据此计算摄像头丢帧。
- `timestamp_ms` 在推理后、发送前生成。两端时间戳差必须先核对时钟同步，只能用于分析发送到接收的时间，不能当作摄像头到浏览器的端到端延迟。本工具保留原始时间戳，不直接报告该延迟。

先测正常网络，再按同样时长分别测试限带宽、增加延迟/抖动和短时断网，保留每轮网络参数、CSV 和板端 `[perf]` 日志。还应记录每轮 JPEG 大小分布和场景，避免把画面复杂度差异误判为网络效果。当前尚未自动施加网络限制；需确认实际数据流的接口及方向，避免影响板卡 SSH 管理连接。

离线 TCP 统计与断线检查（不会打开摄像头）：

```bash
python3 -m unittest discover -s tests -p test_tcp_stats.py -v
```
