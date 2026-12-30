"""CVM0146 EVB 单文件升级。检查和发送使用同一份不可变镜像。"""
import hashlib
import json
from pathlib import Path
import zlib

from boot_protocol import BuildIdentity, Cancelled, Progress
from driver_catalog import load_driver, load_recovery_drivers
from firmware_image import FirmwareImage
from product_profiles import ProductProfile
from release_manifest import verify_app_manifest
from srecord_image import SRecordImage

EVB = ProductProfile("UFM CVM0146 EVB", 0x7E0, 0x7E8, 500000, False)
BOOT_ID = bytes.fromhex("29c081d4")


def image_identity(image: FirmwareImage) -> BuildIdentity:
    record = image.data[0x400:0x430]
    if len(record) != 48 or record[:8] != b"UFVR" + bytes([1, 48, 0xA0, 0]):
        raise ValueError("缺少有效的 CVM0146 APP 版本记录")
    if record[11] or record[12:44] in (bytes(32), bytes([255]) * 32):
        raise ValueError("APP 版本字段或构建摘要无效")
    if zlib.crc32(record[:44]) != int.from_bytes(record[44:], "little"):
        raise ValueError("APP 版本记录 CRC 不匹配")
    if (int.from_bytes(image.data[4:8], "little") & ~1) < 0x10440:
        raise ValueError("复位入口与版本保留区重叠")
    return BuildIdentity(tuple(record[8:11]), record[12:16])


def load_app(path: Path, real: bool) -> tuple[FirmwareImage, str]:
    if path.suffix.lower() not in (".srec", ".s19", ".s28", ".s37", ".mot"):
        raise ValueError("请选择 APP SREC 文件")
    manifest = path.with_name("manifest.json")
    checks = ["SREC"]
    if manifest.exists():
        package = verify_app_manifest(manifest, path)
        image = package.image
        checks.append("清单和 BIN")
    else:
        record = SRecordImage.open(path)
        image = FirmwareImage.from_srecord(record)
        if real and record.entry != int.from_bytes(image.data[4:8], "little"):
            raise ValueError("SREC 终止入口与复位向量不一致")
    if real:
        identity = image_identity(image)
        checks.append("版本记录")
        report = path.with_name("verification.json")
        if report.exists():
            doc = json.loads(report.read_text(encoding="utf8"))
            if doc["target"] != "app" or doc["build"] != identity.build_id.hex():
                raise ValueError("验证报告角色或 Build ID 与 APP 不符")
            if doc["payload"]["sha256"] != hashlib.sha256(image.data).hexdigest():
                raise ValueError("验证报告摘要与 APP 不符")
            checks.append("编译报告")
    return image, "、".join(checks) + "已核对"


def upgrade(client, image, progress, cancel, *, recovery=False):
    """只读取当前设备的实时状态，不沿用页面显示的旧结论。"""
    expected = image_identity(image)
    if cancel.is_set():
        raise Cancelled()
    if recovery:
        # No programming request, even 10 02, before an approved local pair exists.
        candidates = load_recovery_drivers()
        progress(Progress(0, len(image.data), "尝试一次 V2 恢复会话；不自动重试"))
        client.enter_recovery()
        before = client.query_identity()
        if not before.status.can_program or before.status.version[0] != 2 or before.status.state != 1:
            raise ValueError("未确认 V2 恢复会话或写入许可，未请求擦除")
        boot_id = before.boot.build_id
        driver = candidates.get(boot_id)
        if driver is None:
            raise ValueError("恢复 Boot 无已批准的 Driver 配套，未请求擦除")
        client.download(image, progress, reset_after=True, driver=driver, recovery_session=True)
    else:
        before = client.query_identity()
        from_app = before.status.role == 0xA0
        if not from_app and not before.status.can_program:
            raise ValueError("Boot 当前未授予写入许可或事务仍在进行，未请求擦除")
        boot_id = before.boot.build_id
        legacy = from_app and boot_id == BOOT_ID
        if not from_app and before.status.version[0] == 1:
            # A direct V1 Boot without a build DID cannot be identified safely.
            if boot_id != BOOT_ID:
                raise ValueError("设备 Boot 与已验证的 U7 基线不符，未请求擦除")
            legacy = True

        if legacy:
            boot_id = BOOT_ID
            client.download(image, progress, from_app=from_app, reset_after=True)
        else:
            driver = load_driver(boot_id)
            client.download(image, progress, from_app=from_app, reset_after=True, driver=driver)
    progress(Progress(len(image.data), len(image.data), "等待重启并核对 APP 版本"))
    if cancel.wait(1.0):
        raise Cancelled()
    try:
        after = client.query_identity()
    except Exception as error:
        raise RuntimeError(f"复位已应答，启动结果待核对：{error}") from error
    if after.status.role != 0xA0 or after.app != expected:
        raise ValueError("复位后 APP 身份、软件版本或 Build ID 与文件不符")
    if after.boot.build_id != boot_id:
        raise ValueError("复位后 Boot 构建标识与升级前选定的配套不符")
    return after
