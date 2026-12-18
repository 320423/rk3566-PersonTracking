#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
project_dir="$(cd -- "$script_dir/.." && pwd)"
cd -- "$project_dir"

board="cat@lubancat"
board_dir="/home/cat/myProject/WEVST"

echo "[1/3] 检查板卡连接和检测程序状态……"
ssh -o ConnectTimeout=5 "$board" "
    cd '$board_dir' || exit 1
    if pgrep -x main >/dev/null; then
        echo '检测程序正在运行，请打开监控窗口，点击「停止监控」并确认，再重新执行同步编译。' >&2
        exit 1
    fi
"

echo "[2/3] 同步板端源码和启动脚本……"
scp -o ConnectTimeout=5 -rp src include Makefile Scrip/run_detect.sh "$board:$board_dir/"

echo "[3/3] 在板卡编译……"
ssh -o ConnectTimeout=5 "$board" "cd '$board_dir' && bash -s" <<'REMOTE_BUILD'
set -euo pipefail
chmod +x run_detect.sh

total=$(make --no-print-directory -n main | awk '/BUILD_DONE/ { count++ } END { print count+0 }')
if (( total == 0 )); then
    echo "[####################] 100% 无源码变化，无需重新编译。"
    exit 0
fi

make --no-print-directory -j2 main | awk -v total="$total" '
    function progress(task,    bar, i, filled) {
        filled = int(done * 20 / total)
        for (i = 1; i <= 20; i++)
            bar = bar (i <= filled ? "#" : "-")
        printf "\r[%s] %3d%% (%d/%d) %-40s", bar, int(done * 100 / total), done, total, task
        fflush()
    }
    BEGIN { progress("编译中……") }
    $1 == "BUILD_DONE" { done++; progress($2); next }
    { print; fflush() }
    END { printf "\n" }
'
REMOTE_BUILD

echo "同步、编译完成。"
echo "启动检测：ssh -t $board 'cd $board_dir && ./run_detect.sh'"
