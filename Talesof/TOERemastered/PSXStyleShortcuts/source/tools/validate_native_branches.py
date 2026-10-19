"""核对两条游戏原生动作分支的机器码及输入状态来源。

使用方法：python validate_native_branches.py 游戏目录\\GameNative.dll
此工具只使用 Python 标准库读取文件，不会写入游戏目录。
"""

import pathlib
import sys
from validate_release import check_game_native


# 原版函数的 RVA 和指令均来自用户提供的、已校验的 GameNative.dll。
# 单独列出可确保后续程序版本变化时必须重新逆向，不能盲目复用地址。
BRANCHES = (
    (0x0B570B, 0x0B5712, 0x0B571B, 0x0B5834, 0x40, "LT 测试候选"),
    (0x0B71FB, 0x0B7202, 0x0B720B, 0x0B7324, 0x20, "RT 测试候选"),
)


def main():
    """逐项检查 PE 版本、跳转目标、状态来源，并向使用者输出结果。"""
    if len(sys.argv) != 2:
        print("用法：python validate_native_branches.py 游戏目录\\GameNative.dll")
        return 2
    try:
        game = pathlib.Path(sys.argv[1])
        check_game_native(game)
        data = game.read_bytes()

        # 游戏原版 .text 节映像地址从 RVA 0x1000 开始，磁盘文件起点为 0x400。
        # 只转换此版本已经明确校验过的代码位置，不用于任意未知 PE 节。
        def read_code(rva, amount):
            pos = rva - 0x1000 + 0x400
            if pos < 0 or pos + amount > len(data):
                raise ValueError(f"代码 RVA 越界：0x{rva:X}")
            return data[pos:pos + amount]

        for previous, site, success, fail, action, label in BRANCHES:
            # `mov rax,[rcx+0xF0]` 明确从原游戏角色记录取得控制状态。
            if read_code(previous, 7) != bytes.fromhex("48 8B 81 F0 00 00 00"):
                raise ValueError(f"{label} 的控制状态指针来源发生变化")
            expected = bytes((0x83, 0x38, action, 0x0F, 0x85, 0x19, 0x01, 0x00, 0x00))
            if read_code(site, 9) != expected:
                raise ValueError(f"{label} 的动作比较指令签名发生变化")
            # x86_64 的条件近跳转从整条指令结束位置按有符号偏移寻址。
            if site + 9 != success or success + 0x119 != fail:
                raise ValueError(f"{label} 的原版成功/失败出口不一致")
            # 不靠函数命名猜测成功分支：它从原角色资源字段读取数值。
            if read_code(success, 4) != bytes.fromhex("0F B7 41 34"):
                raise ValueError(f"{label} 的原版资源检查位置发生变化")
            print(f"[通过] {label}：+0x{site:06X}，动作=0x{action:X}，成功=+0x{success:06X}，失败=+0x{fail:06X}")

        # 原生更新函数先保存“当前状态”，再把「本次变化且当前为按下」写入 +4。
        # 因此游戏输入结构中的 +0x04 是按下边沿，不是模拟量阈值。
        if read_code(0x19DC77, 20) != bytes.fromhex(
            "8B 03 41 BB 01 00 00 00 33 C1 89 0B 89 43 0C 23 C1 89 43 04"
        ):
            raise ValueError("游戏原生按下边沿计算与既有记录不一致")
        # 原版适配器直接读取 +0x8C9184，将它作为当帧按钮判断来源。
        if read_code(0x1121EF, 6) != bytes.fromhex("8B 1D 8F 6F 7B 00"):
            raise ValueError("原生适配器按下位引用地址已变化")
        print("[通过] 游戏原生输入采用当帧按下位，不使用外部手柄输入或虚拟组合键")
        print("[注意] 两处分支对应的实际招式名称仍需 Windows 实机测试确认")
        return 0
    except (OSError, ValueError) as exc:
        print(f"[失败] {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
