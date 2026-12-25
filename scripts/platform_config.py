"""Target platform admission shared by project generation and refresh."""
import re
from pathlib import Path

REQUIRED = ("CONFIG_CORE_CM4", "CONFIG_CPU_CVM0146", "CONFIG_UV5")
TASKS = ("CONFIG_TASK_CVM0146_EVB", "CONFIG_TASK_TURN_LAMP",
         "CONFIG_TASK_EVB_BODY_DEMO")


def is_platform_key(key):
    if key == "CONFIG_CORE_MHZ":
        return False
    return (key.startswith(("CONFIG_CPU_", "CONFIG_CORE_", "CONFIG_TASK_"))
            or key in ("CONFIG_UV5", "CONFIG_IAR", "CONFIG_GCC"))


def read_config(path):
    settings = {}
    duplicates = set()
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line.rstrip().endswith("\\"):
            raise ValueError("Configuration does not support line continuation")
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        match = re.fullmatch(r"[ \t]*(CONFIG_\w+)[ \t]*=(.*)", line)
        if not match or "$" in line or line.endswith("\\"):
            raise ValueError("Expected literal CONFIG assignment: " + line)
        key, value = match.groups()
        if key in settings:
            duplicates.add(key)
        settings[key] = value
    return settings, duplicates


def check_platform(settings, duplicates):
    for key in sorted(set(settings) | duplicates):
        if not is_platform_key(key):
            continue
        value = settings[key]
        if value not in ("y", "n"):
            raise ValueError("Expected y or n for EVB build switch: " + key)
        if key in duplicates:
            raise ValueError("Duplicate target configuration: " + key)
        if key not in REQUIRED + TASKS and value != "n":
            raise ValueError("Unsupported target platform or task: " + key)
    for key in REQUIRED:
        if settings.get(key) != "y":
            raise ValueError("CVM0146 target requires " + key)
    enabled = [key for key in TASKS if settings.get(key) == "y"]
    if len(enabled) != 1:
        raise ValueError("CVM0146 target requires exactly one product task")
    return enabled[0]


def read_header(path):
    values = {}
    seen = set()
    duplicates = set()
    in_comment = False
    guard = False
    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if line.endswith("\\"):
            raise ValueError("Configuration header does not support line continuation")
        if in_comment or line.startswith("/*"):
            if "*/" in line:
                if line.split("*/", 1)[1].strip():
                    raise ValueError("Unexpected text after configuration comment")
                in_comment = False
            else:
                in_comment = True
            continue
        if not line:
            continue
        if line == "#pragma once":
            if guard:
                raise ValueError("Duplicate configuration header guard")
            guard = True
            continue
        match = re.fullmatch(r"#[ \t]*(define|undef)[ \t]+(\w+)(.*)", line)
        if not match:
            raise ValueError("Unexpected configuration header directive: " + line)
        action, key, value = match.groups()
        value = value.strip()
        if key == "AUTOCONF_INCLUDED" and action == "define" and not value:
            if guard:
                raise ValueError("Duplicate configuration header guard")
            guard = True
            continue
        if not key.startswith("CONFIG_"):
            raise ValueError("Unexpected configuration header macro: " + key)
        if key in seen:
            duplicates.add(key)
        seen.add(key)
        if action == "define":
            values[key] = value
        elif value:
            raise ValueError("Unexpected configuration undef value: " + key)
        else:
            values.pop(key, None)
    if in_comment or not guard:
        raise ValueError("Expected generated configuration header guard")
    return values, duplicates


def check_header_platform(values, duplicates, task):
    expected = set(REQUIRED + (task,))
    actual = {key for key in values if is_platform_key(key)}
    for key in sorted(expected | actual | {key for key in duplicates if is_platform_key(key)}):
        if key not in expected or values.get(key) != "1" or key in duplicates:
            raise ValueError("Configuration mismatch: " + key)


def check_keil_target(tree):
    targets = tree.findall(".//Target")
    if len(targets) != 1:
        raise ValueError("Expected one CVM0146 target")
    target = targets[0]
    compiler = target.findtext(".//pCCUsed", "")
    if (target.findtext(".//Device") != "CVM0146"
            or 'CPUTYPE("Cortex-M4")' not in target.findtext(".//Cpu", "")
            or target.findtext(".//uAC6") != "1"
            or not re.fullmatch(r"\d+::V6\.\d+(?:\.\d+)?::ARMCLANG", compiler)):
        raise ValueError("Expected CVM0146 Cortex-M4 with ARMClang 6")
