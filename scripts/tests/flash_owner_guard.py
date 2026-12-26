"""Guard the CVM0146 Flash command-owner boundary in product sources.

This is a conservative token check for repository source paths, including
macro aliases and directly inlined register accesses. It is not a proof
against arbitrary C pointer arithmetic or binary libraries; target link
and disassembly inspection are also required for each shipped image.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
VENDOR = "src/cpu/cvm0146/sdk/"
FRONTEND = "src/drivers/flash/flash_cvm0146.c"
OWNER = "src/drivers/flash/flash_ftfc_cvm0146.c"
PRIVATE_HEADER = "src/drivers/flash/flash_ftfc_cvm0146.h"
STARTUP = "src/cpu/cvm0146/system_cvm0146.c"
SYS_STARTUP = "src/lib/sys/sys_cvm0146.c"
REGISTER_ACCESS = re.compile(
    r'\b(?:FtfcReg\w*|FTFC\w*|FCCOB\w*|FSTAT|FCNFG|PFPROT[01]|DFPROT|EFPROT|'
    r'FlashDrv\w*|FLASHDRV_FLEXRAM_ADDR|flashDrv)\b|'
    r'\b(?:flash_drv|ftfc_reg|flash_ftfc_cvm0146)\.h\b|\bftfc_\w+\b')
HEX = re.compile(r'\b0[xX][0-9a-fA-F]+[uUlL]*\b')
LEGACY = re.compile(r'\bFlashDrv_(?!Opcmd_t\b)\w+\b')
STARTUP_TIMING = re.compile(r'\bFtfcReg_SetFcnfgBusReadTm\s*\(\s*FTFC\s*,\s*[02]\s*\)')
# SYS-FL01 permits a single literal read, only as a local const initializer.
SYS_STATUS_READ = re.compile(r'(?m)^\s*const uint32_t flash_status = cvm_mcu\.flashDrv\.reg->FSTAT;[^\S\n]*$')
SYS_STATUS_MASK = re.compile(r'\bFTFC_FSTAT_(?:FL_DONE|FL_ERRF)_MASK\b')


def source_violations(path, source):
    """Return suspicious token locations in one active source (comments excluded)."""
    if path.startswith(VENDOR):
        return []  # Vendor source integrity is checked separately against original hashes.
    source = re.sub(r'/\*.*?\*/|//[^\n]*', lambda m: '\n' * m.group().count('\n'), source, flags=re.S)
    if path in (OWNER, PRIVATE_HEADER):
        # The private implementation may use vendor registers/types but not legacy command APIs.
        matches = list(LEGACY.finditer(source))
    else:
        if path == STARTUP:
            source = STARTUP_TIMING.sub('', source)
        if path == SYS_STARTUP:
            if len(SYS_STATUS_READ.findall(source)) == 1:
                source = SYS_STATUS_READ.sub(lambda m: "\n" * m.group().count("\n"), source)
                source = SYS_STATUS_MASK.sub("", source)
        if path == FRONTEND:
            # Only the checked interface and the existing instance binding belong here.
            source = re.sub(r'\bftfc_(?:section_checked|read_checked|program_checked|observe_timeout|result_t|timeout_t)\b', '', source)
            source = re.sub(r'\bFTFC_DF_\w+\b|\bflash_ftfc_cvm0146\.h\b|&cvm_mcu\.flashDrv\b', '', source)
        matches = list(REGISTER_ACCESS.finditer(source))
        for match in HEX.finditer(source):
            value = int(match.group().rstrip('uUlL'), 16)
            if 0x40020000 <= value < 0x40020030 or 0x14000000 <= value < 0x14001000:
                matches.append(match)
    return [(source.count('\n', 0, m.start()) + 1, m.group()) for m in matches]


def audit(root=ROOT):
    errors = []
    for folder in ('src', 'project', 'templates/cvm0146-uv5'):
        for path in (root / folder).rglob('*'):
            if path.suffix.lower() not in ('.c', '.h', '.s', '.inc', '.cpp', '.hpp') or not path.is_file():
                continue
            relative = path.relative_to(root).as_posix()
            if relative.startswith(VENDOR):
                continue
            source = path.read_text(encoding='utf-8', errors='replace')
            errors.extend((relative, line, token) for line, token in source_violations(relative, source))
    return errors


if __name__ == '__main__':
    violations = audit()
    for path, line, token in violations:
        print(f'{path}:{line}: Flash owner violation: {token}')
    sys.exit(bool(violations))
