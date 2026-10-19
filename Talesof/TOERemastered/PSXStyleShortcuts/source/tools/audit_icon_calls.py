"""只读核验六个图标转换调用位置，确保诊断不会跳到错误的游戏函数。

使用：python audit_icon_calls.py <游戏目录中的 GameNative.dll>

操作位到图标号的对应关系，仅描述游戏自身的原生代码。
当前工具不会判断哪一处调用属于“术·技”菜单；该结论必须由实机日志验证。
"""
from __future__ import annotations

import hashlib
import pathlib
import struct
import sys

TARGET_SHA256 = "6488be2ce5ecc1dc9fc0216aa2462ec9aeba7a464468d5fd61ad3c2a8356849b"
ICON_CONVERT_RVA = 0x13D70
CALLS = (
    (0x1425C, "通用提示绘制路径"),
    (0x2275B9, "界面图标候选入口甲"),
    (0x22765C, "界面图标候选入口乙"),
    (0x2276E9, "界面图标候选入口丙"),
    (0x227C5C, "界面图标候选入口丁"),
    (0x250B19, "另一界面图标候选入口"),
)
BUTTON_MAPPING = (
    (0x13D9F, "81 F9 00 01 00 00", "LB", 4),
    (0x13DC0, "81 F9 00 00 04 00", "LT", 6),
    (0x13DB5, "81 F9 00 00 08 00", "RT", 7),
)


def rva_to_offset(data: bytes, rva: int) -> int:
    """利用 PE 节表把运行时相对地址转换为文件偏移，避免直接用 RVA 读磁盘。"""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count = struct.unpack_from("<H", data, pe + 6)[0]
    size = struct.unpack_from("<H", data, pe + 20)[0]
    first = pe + 24 + size
    for i in range(count):
        p = first + i * 40
        virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from("<IIII", data, p + 8)
        if virtual_address <= rva < virtual_address + max(virtual_size, raw_size):
            return raw_offset + rva - virtual_address
    raise ValueError(f"无法定位原生代码地址：0x{rva:X}")


def verify(path: pathlib.Path) -> None:
    """先检查完整文件哈希，再计算六处 CALL 真实跳转目标。"""
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != TARGET_SHA256:
        raise ValueError("游戏 GameNative.dll 哈希不一致，不允许安装固定地址的图标追踪")
    for address, description in CALLS:
        p = rva_to_offset(data, address)
        if data[p] != 0xE8:
            raise ValueError(f"0x{address:06X} 不是预期的 E8 直接调用")
        displacement = struct.unpack_from("<i", data, p + 1)[0]
        target = address + 5 + displacement
        if target != ICON_CONVERT_RVA:
            raise ValueError(f"0x{address:06X} 实际调用 0x{target:06X}，并非图标转换器")
        print(f"[确认] GameNative+0x{address:06X} → +0x{target:06X}：{description}")
    for address, hexbytes, name, icon_id in BUTTON_MAPPING:
        p = rva_to_offset(data, address)
        expected = bytes.fromhex(hexbytes)
        if data[p:p + len(expected)] != expected:
            raise ValueError(f"{name} 的原生图标编号指令发生变化")
        print(f"[确认] {name} 可由原生图标转换器返回编号 {icon_id}")
    print("[边界] 未证明六个调用点中哪个属于术·技菜单；须使用 --log 实机获取调用对照。")


def main() -> int:
    """报告验证失败的具体原因，不修改用户提供的原版文件。"""
    if len(sys.argv) != 2:
        print("用法：python audit_icon_calls.py <游戏目录中的 GameNative.dll>")
        return 2
    try:
        verify(pathlib.Path(sys.argv[1]))
        return 0
    except (OSError, ValueError, struct.error) as exc:
        print(f"[失败] {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
