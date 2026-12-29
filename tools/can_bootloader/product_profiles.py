"""Load product JSON; TX/RX are in the PC's perspective. Author: binbina."""

from dataclasses import dataclass
from pathlib import Path
import json

PROFILE_PATH = Path(__file__).with_name("products.json")


@dataclass(frozen=True, slots=True)
class ProductProfile:
    product_name: str
    tx_id: int
    rx_id: int
    bitrate: int
    simulation_only: bool

    @property
    def real_query_allowed(self) -> bool:
        # Only the existing demonstrated EVB contract; new products require approval.
        return not self.simulation_only and (self.tx_id, self.rx_id, self.bitrate) == (0x7E0, 0x7E8, 500000)


def _id(value: object) -> int:
    if type(value) is str:
        value = int(value, 0)
    if type(value) is not int or not 0 <= value <= 0x7ff:
        raise ValueError("产品 TX/RX ID 必须是 11 位标准 CAN ID")
    return value


def _unique_keys(pairs: list[tuple[str, object]]) -> dict[str, object]:
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"JSON 字段重复：{key}")
        result[key] = value
    return result


def load_profiles(path: str | Path = PROFILE_PATH) -> list[ProductProfile]:
    with Path(path).open(encoding="utf-8") as source:
        root = json.load(source, object_pairs_hook=_unique_keys)
    items = root.get("products") if isinstance(root, dict) else None
    if not isinstance(items, list) or not items:
        raise ValueError("产品配置为空或格式错误")
    profiles = []
    names = set()
    for item in items:
        if not isinstance(item, dict) or set(item) != {"product_name", "tx_id", "rx_id", "bitrate", "simulation_only"}:
            raise ValueError("产品配置字段缺失或未知")
        name = item["product_name"]
        if not isinstance(name, str) or not name.strip() or name in names:
            raise ValueError("产品名称为空或重复")
        tx, rx = _id(item["tx_id"]), _id(item["rx_id"])
        bitrate, simulation = item["bitrate"], item["simulation_only"]
        if tx == rx or type(bitrate) is not int or bitrate not in (125000, 250000, 500000, 1000000):
            raise ValueError("TX/RX 冲突或不支持的波特率")
        if type(simulation) is not bool:
            raise ValueError("simulation_only 必须是布尔值")
        profile = ProductProfile(name, tx, rx, bitrate, simulation)
        if not simulation and not profile.real_query_allowed:
            raise ValueError("未验证的产品必须声明 simulation_only=true")
        profiles.append(profile)
        names.add(name)
    return profiles
