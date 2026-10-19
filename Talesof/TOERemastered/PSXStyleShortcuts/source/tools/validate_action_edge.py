"""只读校验当前原生动作边沿 Hook 的机器码与游戏输入来源。

设计原则：验证时只访问用户指定的游戏原始文件，不修改任何内容。
RVA 是相对虚拟地址；原版 .text 文件偏移需要根据 PE 节表换算。
该工具用于提前阻止不匹配游戏版本上的跳板安装，不能代替实机验收。
"""

from pathlib import Path
import struct
import sys
from validate_release import check_game_native


def read_rva(data: bytes, rva: int, size: int) -> bytes:
    """从 PE 节表精确换算内存 RVA 到磁盘偏移，不依赖固定节布局。"""
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    section_count = struct.unpack_from("<H", data, pe + 6)[0]
    optional_size = struct.unpack_from("<H", data, pe + 20)[0]
    sections = pe + 24 + optional_size
    for i in range(section_count):
        at = sections + i * 40
        virtual_size, va, raw_size, raw_offset = struct.unpack_from("<IIII", data, at + 8)
        if va <= rva and rva + size <= va + max(virtual_size, raw_size):
            offset = raw_offset + rva - va
            if offset + size > len(data):
                break
            return data[offset:offset + size]
    raise ValueError(f"RVA 0x{rva:X} 不在有效文件节范围内")


def main() -> int:
    """校验早期入口、输入位、战斗数据和被替换的原版状态边沿算法。"""
    if len(sys.argv) != 2:
        print("用法：python validate_action_edge.py 游戏目录\\GameNative.dll")
        return 2
    try:
        path = Path(sys.argv[1])
        check_game_native(path)
        data = path.read_bytes()
        expected = (
            (0x112375, "41 8B C1 F7 D0 23 C7 89 05 22 C8 1B 01", "动作边沿计算及原始写入"),
            (0x112382, "0F B7 C7 41 3B C1", "边沿计算之后的原始续行"),
            (0x1122E5, "83 CA 20", "原版内部 0x20 控制位"),
            (0x112324, "83 CA 40", "原版内部 0x40 控制位"),
            (0x19DC7F, "33 C1 89 0B 89 43 0C 23 C1 89 43 04", "Unity 逻辑输入的原生边沿生成"),
            (0x5D4AB, "80 B8 20 01 00 00 00", "原生 LB 操作映射"),
            (0x5D4E7, "80 B8 38 01 00 00 00", "原生 LT 操作映射"),
            (0x5D501, "80 B8 80 01 00 00 00", "原生 RT 操作映射"),
            (0xD3090, "4C 8B 35 41 BC 1F 01", "活动角色数组"),
            (0xD307E, "44 38 25 63 BC 1F 01", "活动角色计数"),
        )
        for rva, hex_code, explanation in expected:
            signature = bytes.fromhex(hex_code)
            if read_rva(data, rva, len(signature)) != signature:
                raise ValueError(f"{explanation} 不匹配：GameNative+0x{rva:X}")
            print(f"[通过] {explanation}：+0x{rva:06X}")
        print("[确认] 新 Hook 在游戏自己的动作边沿计算前，不再于最终提交处修改数值")
        print("[提醒] 0x40/0x20 仍需与 LB+B/LB+A 的实机动作结果对照")
        return 0
    except (OSError, ValueError, struct.error) as error:
        print(f"[失败] {error}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
