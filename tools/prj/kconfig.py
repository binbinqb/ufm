"""标准 Kconfig 求值。所有配置键必须先在 catalog/Kconfig 登记。"""
import re
from pathlib import Path
import tempfile

import kconfiglib


CATALOG = Path(__file__).resolve().parent / "catalog"
KCONFIG = CATALOG / "Kconfig"


def parse(data):
    """读取产品配置，拒绝重复键与非法行。"""
    values = {}
    for line in data.decode("utf-8-sig").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        key, sep, value = line.partition("=")
        if not sep or not key.startswith("CONFIG_") or key in values:
            raise ValueError("配置行错误或重复 " + line)
        values[key] = value.strip()
    return values


def check_literals(given, declared):
    """按符号类型核对字面值，避免 Kconfiglib 静默截断或回退默认值。"""
    for key, value in given.items():
        symbol = declared.get(key)
        if symbol is None:
            raise ValueError("配置键未登记 " + key)
        if symbol.type == kconfiglib.BOOL:
            if value not in ("y", "n"):
                raise ValueError(key + " 需要 y 或 n")
        elif symbol.type == kconfiglib.INT:
            if not re.fullmatch("[0-9]+", value):
                raise ValueError(key + " 需要十进制整数")
        elif symbol.type == kconfiglib.HEX:
            if not re.fullmatch("0x[0-9A-Fa-f]+", value):
                raise ValueError(key + " 需要 0x 开头的十六进制数")
        else:
            raise ValueError(key + " 类型暂不支持")


def evaluate(data):
    """返回选源和生成头文件用的值；关闭的布尔项不定义。"""
    conf = kconfiglib.Kconfig(str(KCONFIG), warn_to_stderr=False)
    declared = {"CONFIG_" + name: sym for name, sym in conf.syms.items() if sym.nodes}
    given = parse(data)
    check_literals(given, declared)
    with tempfile.NamedTemporaryFile("w", suffix=".config", delete=False, encoding="utf-8") as temp:
        temp.write(data.decode("utf-8-sig"))
        path = temp.name
    try:
        conf.load_config(path)
    finally:
        Path(path).unlink(missing_ok=True)
    values = {}
    for key, symbol in declared.items():
        value = symbol.str_value
        if value == "y":
            value = "1"
        elif value == "n":
            if given.get(key) == "y":
                raise ValueError(key + " 已请求开启但依赖未满足")
            continue
        values[key] = value
    return values


def defaults():
    """返回 Kconfig 全部符号的默认值，用于锁定平台参数。"""
    return evaluate(b"")


def apply_options(data, enable, options):
    """按界面勾选更新新建工程的配置文本，模块开关只写一处。"""
    for key in enable:
        if key not in options:
            raise ValueError("未知模块开关 " + key)
    lines = []
    seen = set()
    for line in data.decode("utf-8-sig").splitlines():
        key, sep, _ = line.partition("=")
        if sep and key in options:
            lines.append(key + "=" + ("y" if key in enable else "n"))
            seen.add(key)
        else:
            lines.append(line)
    for key in options:
        if key not in seen:
            lines.append(key + "=" + ("y" if key in enable else "n"))
    return ("\n".join(lines) + "\n").encode()
