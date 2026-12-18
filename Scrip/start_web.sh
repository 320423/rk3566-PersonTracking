#!/usr/bin/env bash
set -e

script_dir="$(cd -- "$(dirname -- "$0")" && pwd)"
project_dir="$(cd -- "$script_dir/.." && pwd)"
exec "/mnt/e/Linux开发/LuBanCat1/Project/弱网络边缘视觉语义传输系统/.venv-py311/Scripts/python.exe" -u "$(wslpath -w "$project_dir/web/web_receiver.py")" --port 5001 --web-port 8081
