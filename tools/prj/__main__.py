"""从仓库任意工作目录启动本地工程窗口。"""
from pathlib import Path

import gui


if __name__ == "__main__":
    gui.run(Path(__file__).resolve().parents[2])
