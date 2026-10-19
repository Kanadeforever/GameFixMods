"""静态复核游戏原生帧处理入口、战斗管理器引用及与输入的真实调用关系。

本工具只读取与项目匹配的 GameNative.dll，不安装 Hook、不启动游戏、
不模拟按钮，也不根据相邻地址推测函数语义。

运行：python trace_battle_chain.py "游戏目录\\GameNative.dll"
"""

import bisect
import hashlib
import pathlib
import struct
import sys

# 同目录模块仅用于读取 PE；关闭字节码缓存，避免只读审计产生多余文件。
sys.dont_write_bytecode = True

from audit_native_inputs import EXPECTED_SHA256, PortableExecutable


# 每条边来自反汇编中确切的 call rel32 指令。
# 同一个函数存在两条不同的后续处理路径，应分别核对，不能凭其中某条声称找到了技能。
FRAME_CALLS = (
    ("第一条帧路径：读取原生输入", 0x11C860, 0x19DBC0),
    ("第一条帧路径：输入后续更新", 0x11C865, 0x11C0A0),
    ("第一条帧路径：游戏帧处理", 0x11C86A, 0x0D2C80),
    ("第二条帧路径：读取原生输入", 0x11CA7F, 0x19DBC0),
    ("第二条帧路径：输入后续更新", 0x11CA84, 0x11C0A0),
    ("第二条帧路径：另一处理入口", 0x11CA89, 0x084210),
)

# 以下是 RIP 相对访问的具体内存地址。虽然管理器指针相邻，
# 但每条指令只能证明访问对应的一个地址，不能推断它们属于相同对象。
GLOBAL_REFERENCES = (
    ("帧处理：游戏通用操作状态", 0x0D2DAD, 0x08C9180),
    ("帧处理：其他全局管理器", 0x0D2CB6, 0x0644A00),
    ("帧处理：其他全局管理器", 0x0D2F04, 0x0644A00),
    ("帧处理：战斗管理器", 0x0D2F50, 0x06449D8),
    ("帧处理：战斗管理器", 0x0D30E1, 0x06449D8),
)

# 这里另行检查在相同帧处理函数内读取的运行时状态字。
# 掩码为 0x2000 并不证明这个状态字就是 A 键，因为字段可能拥有不同语义。
STATE_TESTS = (
    ("游戏状态数组的第一个成员", 0x0D2F86, 0x012CEBA4, 0x00002000),
    ("游戏状态数组的第二个成员", 0x0D2FC4, 0x012CEBC4, 0x00002000),
)


def read_function_ranges(pe: PortableExecutable) -> list[tuple[int, int]]:
    """读取 PE 自带的异常处理函数边界，确认调用链位于哪个函数内。"""
    for name, rva, _virtual_size, raw_size, raw_offset in pe.sections:
        if name != ".pdata":
            continue
        # Windows x64 的 RUNTIME_FUNCTION 由起点、终点、展开信息 RVA 组成。
        # 每条恰好 12 字节，只记录落在真实 .text 内的完整范围。
        start_text, code = pe.code_section()
        code_end = start_text + len(code)
        result = []
        for offset in range(raw_offset, raw_offset + raw_size - 11, 12):
            begin, end, _unwind = struct.unpack_from("<III", pe.content, offset)
            if start_text <= begin < end <= code_end:
                result.append((begin, end))
        result.sort()
        return result
    raise ValueError("未找到 .pdata 函数范围表")


def containing_function(ranges: list[tuple[int, int]], rva: int) -> tuple[int, int]:
    """把一条指令的地址映射回包含它的原生函数；不能仅使用最近一个函数名猜测。"""
    beginnings = [item[0] for item in ranges]
    index = bisect.bisect_right(beginnings, rva) - 1
    if index < 0 or not ranges[index][0] <= rva < ranges[index][1]:
        raise ValueError(f"0x{rva:X} 不属于已确认的展开函数范围")
    return ranges[index]


def check_relative_call(pe: PortableExecutable, source: int, expected: int) -> None:
    """对真实 E8 调用指令做精确解码，验证游戏的完整调用先后次序。"""
    data = pe.read_rva(source, 5)
    if data[0] != 0xE8:
        raise ValueError(f"调用点 0x{source:X} 已不再是直接 call 指令")
    delta = struct.unpack_from("<i", data, 1)[0]
    actual = source + 5 + delta
    if actual != expected:
        raise ValueError(f"0x{source:X} 目标变化：0x{actual:X}，预期 0x{expected:X}")


def check_global_reference(pe: PortableExecutable, instruction: int, expected: int) -> None:
    """根据 x64 RIP 相对位移还原真实全局地址，区别相邻的管理器。"""
    data = pe.read_rva(instruction, 7)
    # 同一游戏函数既会用 64 位 mov，也会用 32 位 mov 读取全局字段。
    # 64 位指令为 48 8B /r disp32（7 字节）；32 位为 8B /r disp32（6 字节）。
    # 分别解析，避免误把数据位宽不同的合法指令报告为地址不符。
    if data[:2] == b"\x48\x8B" and data[2] & 0xC7 == 0x05:
        size, displacement_offset = 7, 3
    elif data[0] == 0x8B and data[1] & 0xC7 == 0x05:
        size, displacement_offset = 6, 2
    else:
        raise ValueError(f"0x{instruction:X} 不符合预期的 RIP 相对全局读取")
    actual = instruction + size + struct.unpack_from("<i", data, displacement_offset)[0]
    if actual != expected:
        raise ValueError(f"0x{instruction:X} 实际引用 0x{actual:X}，不是 0x{expected:X}")


def check_state_test(pe: PortableExecutable, instruction: int, expected: int, mask: int) -> None:
    """验证状态字测试，同时强调掩码不等价于已经识别的招式事件。"""
    data = pe.read_rva(instruction, 10)
    if data[:2] != b"\xF7\x05":
        raise ValueError(f"0x{instruction:X} 不是预期的 DWORD 状态测试")
    actual = instruction + 10 + struct.unpack_from("<i", data, 2)[0]
    actual_mask = struct.unpack_from("<I", data, 6)[0]
    if actual != expected or actual_mask != mask:
        raise ValueError(f"0x{instruction:X} 的状态字地址或掩码不匹配")


def main() -> int:
    """只生成可复核的证据索引，任何匹配结果都不能自动升级为技能入口。"""
    if len(sys.argv) != 2:
        print('用法：python trace_battle_chain.py "路径\\GameNative.dll"')
        return 2
    try:
        content = pathlib.Path(sys.argv[1]).read_bytes()
        if hashlib.sha256(content).hexdigest() != EXPECTED_SHA256:
            raise ValueError("原生模块 SHA-256 不匹配，禁止套用当前版本的固定地址")
        pe = PortableExecutable(content)
        functions = read_function_ranges(pe)
        main_start, main_end = containing_function(functions, 0x11C860)
        if containing_function(functions, 0x11CA7F) != (main_start, main_end):
            raise ValueError("两条帧处理路径已不在同一个原生函数内")
        print(f"[确认] 原生模块哈希匹配；已读取 {len(functions)} 个异常处理函数边界")
        print(f"[帧循环] 两条输入调用路径均位于 GameNative+0x{main_start:X} 至 +0x{main_end:X}")
        for title, source, target in FRAME_CALLS:
            if containing_function(functions, source) != (main_start, main_end):
                raise ValueError(f"调用点 0x{source:X} 已移出已知帧循环")
            check_relative_call(pe, source, target)
            print(f"[确认] {title}：+0x{source:06X} → +0x{target:06X}")
        handler = containing_function(functions, 0x0D2F50)
        if handler != containing_function(functions, 0x0D30E1):
            raise ValueError("两条战斗单例引用不在同一个处理函数内")
        print(f"[候选范围] 下游帧处理函数：+0x{handler[0]:06X} 至 +0x{handler[1]:06X}")
        for title, source, target in GLOBAL_REFERENCES:
            check_global_reference(pe, source, target)
            print(f"[确认] {title}：+0x{source:06X} → +0x{target:06X}")
        for title, source, target, mask in STATE_TESTS:
            check_state_test(pe, source, target, mask)
            print(f"[确认] {title}：+0x{source:06X} 读取 +0x{target:06X}，掩码 0x{mask:X}")
        print("[边界] 仅确定通用输入更新与后续帧处理的调用次序；不是技能分派函数证明")
        print("[边界] 同一函数引用战斗管理器与状态字，不代表这些状态字是 LT/RT 或招式事件")
        return 0
    except (OSError, ValueError, struct.error) as error:
        print(f"[失败] {error}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
