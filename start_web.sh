#!/usr/bin/env bash
set -e

script_dir="$(cd -- "$(dirname -- "$0")" && pwd)"
exec "/mnt/e/Linux开发/LuBanCat1/Project/弱网络边缘视觉语义传输系统/.venv-py311/Scripts/python.exe" -u "$(wslpath -w "$script_dir/web_receiver.py")" --port 5001 --web-port 8081
