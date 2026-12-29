"""启动本地 WebView2 窗口，浏览器缓存与产品工程分开。"""
from pathlib import Path
import os

import webview

from api import WebApi


def run(root, test=None):
    page = Path(__file__).resolve().parent / "webui/index.html"
    cache = Path(os.environ["LOCALAPPDATA"]) / "UFM" / "prj" / "WebView2"
    window = webview.create_window(
        "UFM · 工程工作台", str(page), js_api=WebApi(root),
        width=1140, height=790, min_size=(940, 690),
        background_color="#f5f7f8", text_select=True, hidden=test is not None)
    webview.start(test, (window,), gui="edgechromium",
                  private_mode=False, storage_path=str(cache))
