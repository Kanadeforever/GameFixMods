"""只读检查游戏原生按钮图标编号及几处界面候选调用点。

使用方式：python audit_skill_icons.py 路径\\GameNative.dll
需要用户已有的原版 DLL，不修改游戏数据或游戏安装目录。
"""

from __future__ import annotations

import hashlib
import pathlib
import struct
import sys

GAME_SHA256 = "6488be2ce5ecc1dc9fc0216aa2462ec9aeba7a464468d5fd61ad3c2a8356849b"

# 这些指令是原版比较图标输入位的直接证据，值经过寄存器返回。
# 按键编号不是游戏技能编号，不可拿来修改输入事件。
SITES = (
    (0x13D73, "81 F9 00 20 00 00", "A 操作位 0x2000 -> 图标编号 0"),
    (0x13D7E, "81 F9 00 40 00 00", "B 操作位 0x4000 -> 图标编号 1"),
    (0x13D9F, "81 F9 00 01 00 00", "LB 操作位 0x0100 -> 图标编号 4"),
    (0x13DB5, "81 F9 00 00 08 00", "RT 操作位 0x80000 -> 图标编号 7"),
    (0x13DC0, "81 F9 00 00 04 00", "LT 操作位 0x40000 -> 图标编号 6"),
    (0x2275B9, "E8 B2 C7 DE FF", "界面提示槽 1：调用转换函数"),
    (0x22765C, "E8 0F C7 DE FF", "界面提示槽 2：调用转换函数"),
    (0x2276E9, "E8 82 C6 DE FF", "界面提示槽 3：调用转换函数"),
    (0x227C5C, "E8 0F C1 DE FF", "另一界面调用现场"),
)


def locate_rva(content: bytes, rva: int) -> int:
    """根据真实 PE 节表转换 RVA，不能假定所有节的磁盘偏移相同。"""
    pe = struct.unpack_from("<I", content, 0x3C)[0]
    section_count = struct.unpack_from("<H", content, pe + 6)[0]
    optional_size = struct.unpack_from("<H", content, pe + 20)[0]
    first_section = pe + 24 + optional_size
    for i in range(section_count):
        begin = first_section + i * 40
        virtual_size, virtual_rva, raw_size, raw_offset = struct.unpack_from("<IIII", content, begin + 8)
        if virtual_rva <= rva < virtual_rva + max(virtual_size, raw_size):
            return raw_offset + rva - virtual_rva
    raise ValueError(f"无法找到 RVA {rva:08X} 对应的文件节")


def main() -> int:
    """确认源文件是既定版本，再逐点核对指令；发现变化直接停止。"""
    if len(sys.argv) != 2:
        print("用法：python audit_skill_icons.py 路径\\GameNative.dll")
        return 2
    try:
        content = pathlib.Path(sys.argv[1]).read_bytes()
        if hashlib.sha256(content).hexdigest() != GAME_SHA256:
            raise ValueError("GameNative 哈希不是本项目已确认版本")
        for rva, hex_bytes, description in SITES:
            expected = bytes.fromhex(hex_bytes)
            offset = locate_rva(content, rva)
            if content[offset:offset + len(expected)] != expected:
                raise ValueError(f"原版指令不匹配：RVA {rva:08X} / {description}")
            print(f"[确认] GameNative+0x{rva:06X}：{description}")
        print("[边界] 只能证明图标编号映射与界面绘制候选存在；技能设置页面的最后两行尚未定位，不可直接修改。")
        return 0
    except (OSError, ValueError, struct.error) as exc:
        print(f"[失败] {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
