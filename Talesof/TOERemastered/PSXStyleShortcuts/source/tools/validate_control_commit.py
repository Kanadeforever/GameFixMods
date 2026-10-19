"""只读核实原版战斗控制指令提交点及其输入来源。

此工具不写入 GameNative.dll，也不修改任何游戏文件。标准库即可运行。
给第一次接手工程的人：RVA 是模块加载基址之外的相对地址，
磁盘中 .text 的偏移与 RVA 相差 0xC00 字节，不能直接用 RVA 读取文件。
"""

from pathlib import Path
import sys
from validate_release import check_game_native


# 原生控制函数保存最终操作位的两条连续指令，被替换后必须在跳板中重放。
CONTROL_COMMIT_RVA = 0x1123F2
CONTROL_COMMIT_BYTES = bytes.fromhex(
    "89 3D A8 C7 1B 01 89 1D AA C7 1B 01"
)


def read_instruction(data: bytes, rva: int, size: int) -> bytes:
    """使用已核实的游戏 .text 节布局读取指定机器码。"""
    offset = rva - 0x1000 + 0x400
    if offset < 0 or offset + size > len(data):
        raise ValueError(f"机器码位置越界：0x{rva:X}")
    return data[offset:offset + size]


def main() -> int:
    """核对游戏版本、两项原生触发位、战斗活动角色字段与修改位置。"""
    if len(sys.argv) != 2:
        print("用法：python validate_control_commit.py 游戏目录\\GameNative.dll")
        return 2
    try:
        game = Path(sys.argv[1])
        check_game_native(game)
        data = game.read_bytes()
        expected = (
            (CONTROL_COMMIT_RVA, CONTROL_COMMIT_BYTES, "原生控制提交两条 MOV"),
            (0x19DC7F, bytes.fromhex("33 C1 89 0B 89 43 0C 23 C1 89 43 04"), "原生按下边沿算法"),
            (0x5D4E7, bytes.fromhex("80 B8 38 01 00 00 00"), "原生 LT 逻辑操作来源"),
            (0x5D4F0, bytes.fromhex("81 4B 04 00 00 04 00"), "原生 LT 操作位"),
            (0x5D501, bytes.fromhex("80 B8 80 01 00 00 00"), "原生 RT 逻辑操作来源"),
            (0x5D50A, bytes.fromhex("81 4B 04 00 00 08 00"), "原生 RT 操作位"),
            (0xD3090, bytes.fromhex("4C 8B 35 41 BC 1F 01"), "活动战斗角色数组"),
            (0xD307E, bytes.fromhex("44 38 25 63 BC 1F 01"), "活动战斗角色数"),
            (0xD2F50, bytes.fromhex("48 8B 05 81 1A 57 00"), "战斗帧管理器引用"),
        )
        for rva, signature, meaning in expected:
            found = read_instruction(data, rva, len(signature))
            if found != signature:
                raise ValueError(f"{meaning} 在 RVA=0x{rva:X} 的机器码不匹配")
            print(f"[通过] {meaning}：+0x{rva:06X}")
        # 有效性检查：原版按下位被收集到 +4，并非自制轴阈值。
        print("[通过] 游戏自行提供 LT/RT 输入，且存在战斗活动角色数据")
        print("[注意] 原版动作位与目标 LB+B/A 技能的对应关系尚需实机核查")
        return 0
    except (OSError, ValueError) as exc:
        print(f"[失败] {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
