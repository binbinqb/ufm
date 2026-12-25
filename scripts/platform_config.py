"""Target platform admission shared by project generation and refresh."""
import re
import shlex
from pathlib import Path

REQUIRED = ("CONFIG_CORE_CM4", "CONFIG_CPU_CVM0146", "CONFIG_UV5")
TASKS = ("CONFIG_TASK_CVM0146_EVB", "CONFIG_TASK_TURN_LAMP",
         "CONFIG_TASK_EVB_BODY_DEMO")


CLOCK_VALUES = {"CONFIG_HSE_VALUE": "16000000", "CONFIG_LSE_VALUE": "32768",
                "CONFIG_CORE_MHZ": "120"}
CLOCK_DISABLED = ("CONFIG_WITH_HSE", "CONFIG_WITH_LSE")
MEMORY_VALUES = ("CONFIG_STACK_SIZE", "CONFIG_HEAP_SIZE")


def check_clock_config(settings, duplicates):
    """Validate the fixed production profile and literal stack/heap sizes."""
    for key, expected in CLOCK_VALUES.items():
        if key in duplicates or settings.get(key) != expected:
            raise ValueError(f"Expected unique {key}={expected}")
    for key in CLOCK_DISABLED:
        if key in duplicates or settings.get(key, "n") != "n":
            raise ValueError("Expected disabled clock option: " + key)
    for key in MEMORY_VALUES:
        if key in duplicates or not re.fullmatch(r"[0-9A-Fa-f]+", settings.get(key, "")):
            raise ValueError("Expected unique bare hexadecimal size: " + key)


def check_header_clock(values, duplicates, settings=None):
    """Accept cfgc or Tk literals, returning the stack/heap hexadecimal tokens."""
    for key, expected in CLOCK_VALUES.items():
        if key in duplicates or values.get(key) not in (expected, "(" + expected + ")"):
            raise ValueError("Configuration mismatch: " + key)
    for key in CLOCK_DISABLED:
        if key in duplicates or key in values:
            raise ValueError("Configuration mismatch: " + key)
    sizes = {}
    for key in MEMORY_VALUES:
        token = values.get(key, "")
        # cfgc preserves the bare token; Tk adds 0x. Make always adds 0x.
        if token.startswith("0x"):
            token = token[2:]
        if key in duplicates or not re.fullmatch(r"[0-9A-Fa-f]+", token):
            raise ValueError("Configuration mismatch: " + key)
        if settings is not None and token != settings[key]:
            raise ValueError("Configuration mismatch: " + key)
        sizes[key] = token
    return sizes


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
        # Object-like generated macros separate their names and values.
        if value and value[0] not in " \t":
            raise ValueError("Expected literal configuration macro: " + key)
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


def check_keil_definitions(target, memory_sizes=None):
    """Check actual Keil C/ASM controls, before copying a template or refreshing."""
    expected = {key.removeprefix("CONFIG_"): value for key, value in CLOCK_VALUES.items()}
    for key in MEMORY_VALUES:
        expected[key.removeprefix("CONFIG_")] = None
        if memory_sizes is not None:
            expected[key.removeprefix("CONFIG_")] = "0x" + memory_sizes[key]
    protected = set(expected) | set(CLOCK_VALUES) | set(CLOCK_DISABLED) | set(MEMORY_VALUES)
    protected.add("_USE_EXT_OSC_")
    primary = []
    for language in ("Cads", "Aads"):
        scopes = target.findall("./TargetOption/TargetArmAds/" + language)
        if len(scopes) != 1:
            raise ValueError("Expected one Keil target compiler scope: " + language)
        controls = scopes[0].findall("VariousControls")
        if len(controls) != 1:
            raise ValueError("Expected one Keil target compiler control: " + language)
        primary.append(controls[0])
        for scope in target.findall(".//" + language):
            if len(scope.findall("VariousControls")) > 1:
                raise ValueError("Duplicate Keil compiler controls: " + language)

    def macro_name(token):
        # A function-like definition still defines the leading identifier.
        match = re.match(r"[A-Za-z_][A-Za-z0-9_]*", token.strip().strip("\"'"))
        if match:
            return match.group()
        return ""

    for control in target.findall(".//VariousControls"):
        for field in ("Define", "Undefine", "MiscControls"):
            if len(control.findall(field)) > 1:
                raise ValueError("Duplicate Keil compiler field: " + field)
        found = set()
        for definition in control.findtext("Define", "").split(","):
            name = macro_name(definition)
            if name not in protected:
                continue
            # A template definition would be appended again by native Make.
            if memory_sizes is None or control not in primary or name not in expected:
                raise ValueError("Unsupported Keil macro definition: " + name)
            if name in found or definition.strip() != name + "=" + expected[name]:
                raise ValueError("Conflicting Keil macro definition: " + name)
            found.add(name)
        if memory_sizes is not None and control in primary and found != set(expected):
            missing = sorted(set(expected) - found)
            raise ValueError("Missing Keil macro definitions: " + ", ".join(missing))
        for item in control.findtext("Undefine", "").split(","):
            name = macro_name(item)
            if name in protected:
                raise ValueError("Unsupported Keil macro undefinition: " + name)
        # Known -D/-U spellings, including quoted and separate arguments.
        options = iter(shlex.split(control.findtext("MiscControls", "")))
        for option in options:
            if option in ("-D", "-U"):
                name = macro_name(next(options, ""))
            elif option.startswith(("-D", "-U")):
                name = macro_name(option[2:])
            else:
                continue
            if name in protected:
                raise ValueError("Unsupported Keil macro override: " + name)


def check_keil_target(tree, memory_sizes=None):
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
    check_keil_definitions(target, memory_sizes)
