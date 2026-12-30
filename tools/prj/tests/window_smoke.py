"""在临时仓库中通过真实 WebView2 页面创建并刷新项目。"""
from pathlib import Path
import shutil
import sys
import tempfile
import time


HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE))
import gui


def wait_for(window, expression):
    for attempt in range(100):
        if window.evaluate_js(expression):
            return
        time.sleep(0.1)
    raise AssertionError(window.evaluate_js("document.body.innerText"))


def exercise(window):
    try:
        if not window.events.loaded.wait(60):
            raise RuntimeError("WebView2 未加载")
        wait_for(window, "document.getElementById('generate').disabled === false")
        window.evaluate_js('el("modules").querySelectorAll("input")[1].click()')
        wait_for(window, '!el("generate").disabled && plan.modules.includes("crc")')
        window.evaluate_js("document.getElementById('generate').click()")
        wait_for(window, "!document.getElementById('keil').hidden")
        product = root / "project/demo_a"
        assert (product / "demo_a.uvprojx").is_file()
        assert b"#define CONFIG_DRIVER_CRC 1" in (product / "generated/ulp/config.h").read_bytes()
        main = product / "app/main.c"
        main.write_bytes(main.read_bytes() + b"/* user */\n")
        cfg = product / "config/project.config"
        cfg.write_bytes(cfg.read_bytes().replace(b"0x800", b"0x1000"))
        window.evaluate_js("document.getElementById('review').click()")
        wait_for(window, "document.getElementById('sizes').textContent.includes('4096')")
        window.evaluate_js("document.getElementById('generate').click()")
        wait_for(window, "!document.getElementById('keil').hidden")
        assert b"0x1000" in (product / "link/demo_a.sct").read_bytes()
        assert main.read_bytes().endswith(b"/* user */\n")
        window.evaluate_js("el('new').click()")
        wait_for(window, "!el('role').disabled")
        window.evaluate_js("el('name').value='rear'; el('role').value='cvm0146_app'; el('role').onchange()")
        wait_for(window, "!el('generate').disabled && el('flash').textContent.includes('0x00010000')")
        window.evaluate_js("el('generate').click()")
        wait_for(window, "!el('keil').hidden && el('role').disabled && el('role').value==='cvm0146_app'")
        assert (root / "project/rear/link/rear.sct").is_file()
        results.append("WebView2 create and refresh OK")
    finally:
        window.destroy()


if __name__ == "__main__":
    results = []
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        for path in ["tools/prj/catalog", "templates/common/cvm0146",
                     "templates/cvm0146_app", "templates/cvm0146_bootloader", "templates/cvm0146",
                     "src"]:
            shutil.copytree(HERE.parents[1] / path, root / path)
        gui.run(root, exercise)
        if not results:
            raise SystemExit("WebView2 smoke test failed")
        print(results[0])
