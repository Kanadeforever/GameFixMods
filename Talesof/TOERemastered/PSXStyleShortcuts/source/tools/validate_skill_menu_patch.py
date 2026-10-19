"""验证技能设置菜单最后两行的原生图标替换补丁。

只读取游戏的 GameNative.dll 和本项目 C++ 源码，绝不修改游戏文件。
此检查只确认机器指令位置，不替代游戏实机对 LT/RT 图像的验证。
"""
from __future__ import annotations
import hashlib
import pathlib
import struct
import sys

EXPECTED_SHA256 = "6488be2ce5ecc1dc9fc0216aa2462ec9aeba7a464468d5fd61ad3c2a8356849b"
PATCHES = (
    (0x22589E, bytes.fromhex("E8 6D DB DE FF"), bytes.fromhex("90 90 90 90 90"), "跳过独立的 LB 图标绘制"),
    (0x2258E6, bytes.fromhex("80 C1 64"), bytes.fromhex("80 C1 06"), "将 B/A 类型 100/101 改为 LT/RT 类型 6/7"),
)


def raw_offset(data: bytes, rva: int) -> int:
    """解析 PE 段表，找到原生代码在磁盘文件中的准确位置。"""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    count = struct.unpack_from("<H", data, pe + 6)[0]
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    headers = pe + 24 + optional_size
    for i in range(count):
        header = headers + 40 * i
        virtual_size, virtual_address, raw_size, disk_offset = struct.unpack_from("<IIII", data, header + 8)
        if virtual_address <= rva < virtual_address + max(virtual_size, raw_size):
            return disk_offset + rva - virtual_address
    raise ValueError(f"找不到代码 RVA 0x{rva:X}")


def main() -> int:
    if len(sys.argv) != 2:
        print("用法：python validate_skill_menu_patch.py 游戏目录/GameNative.dll")
        return 2
    data = pathlib.Path(sys.argv[1]).read_bytes()
    if hashlib.sha256(data).hexdigest() != EXPECTED_SHA256:
        print("[失败] GameNative.dll 与目标游戏不一致，不允许固定地址 UI 修改")
        return 1
    for rva, original, replacement, description in PATCHES:
        offset = raw_offset(data, rva)
        if data[offset:offset+len(original)] != original:
            print(f"[失败] {description}：原版指令不匹配")
            return 1
        print(f"[通过] GameNative+0x{rva:X}：{description} ({original.hex()} -> {replacement.hex()})")
    # 图标绘制函数的 xmm1 是横坐标参数，游戏从常量池装入 44.5 到 xmm13。
    # 单独核对坐标指令和常量值，防止维护时误把坐标归零导致图标画在屏幕外。
    coordinate = raw_offset(data, 0x2258BB)
    if data[coordinate:coordinate+4] != bytes.fromhex("41 0F 28 CD"):
        print("[失败] 技能菜单原版图标横坐标指令被修改")
        return 1
    constant = raw_offset(data, 0x524AB8)
    if struct.unpack_from("<f", data, constant)[0] != 44.5:
        print("[失败] 原版横坐标常量不等于 44.5")
        return 1
    print("[通过] 原版横坐标由 xmm13 提供，常量 44.5；新版不再改写此位置")
    print("[提示] 两处修改只作用于技能设置页最后两行；正确位置仍需实机验证。")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
