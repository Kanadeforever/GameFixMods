"""只读审计指定版本 GameNative.dll 中的游戏原生手柄输入流程。

本工具不是运行时补丁，也不替游戏处理任何输入。
它核验已经找到的原生代码指令，并列出输入处理函数的直接调用点。
这样后续逆向时可以逐个核对消费者，不会因为某个地址看起来像技能判定就直接修改游戏。

使用：python audit_native_inputs.py 游戏目录\\...\\GameNative.dll
"""

import hashlib
import pathlib
import struct
import sys


# 文件摘要可以识别原版是否发生变化，避免将相对地址应用到另一版游戏。
EXPECTED_SHA256 = "6488be2ce5ecc1dc9fc0216aa2462ec9aeba7a464468d5fd61ad3c2a8356849b"
EXPECTED_TIMESTAMP = 0x6AA025F0
EXPECTED_SIZE_OF_IMAGE = 0x01322000

# 以下位置来自静态反汇编。每项保存“原生逻辑操作编号、检查字段指令、设置操作位的指令、操作位”。
# 输入记录按 24 字节组织，所以这些检查指令读取的偏移分别等于编号 × 24。
# 记录编号与控制器型号无关，只描述本版游戏的逻辑操作表布局。
OPERATIONS = (
    ("A", 7, 0x5D451, 0x5D45A, 0x00002000),
    ("B", 8, 0x5D433, 0x5D43C, 0x00004000),
    ("LB", 12, 0x5D4AB, 0x5D4B4, 0x00000100),
    ("LT", 13, 0x5D4E7, 0x5D4F0, 0x00040000),
    ("RT", 16, 0x5D501, 0x5D50A, 0x00080000),
)

# 这些指令位置组成游戏已经存在的读取流程：Unity 按钮 → 游戏归并 → 操作位 → 通用调用者。
# 校验它们仅仅确认接口边界，不能据此证明招式的处理入口已经找到。
EXACT_SIGNATURES = (
    ("Unity 按钮回调调用点", 0x57787, bytes.fromhex("FF 15 EB 87 80 00")),
    ("原生输入归并调用点", 0x57792, bytes.fromhex("E8 09 03 00 00")),
    ("通用状态汇总调用点", 0x19DBED, bytes.fromhex("E8 DE F6 EB FF")),
)


class PortableExecutable:
    """把 PE 文件的内存相对地址换算成磁盘偏移，同时保留可执行节的信息。"""

    def __init__(self, content: bytes):
        # 游戏文件是 64 位 PE。先检查文件头，防止因错误偏移读取无效数据。
        if len(content) < 0x200 or content[:2] != b"MZ":
            raise ValueError("文件不是有效的 PE 程序")
        pe_offset = struct.unpack_from("<I", content, 0x3C)[0]
        if pe_offset + 0x110 > len(content) or content[pe_offset:pe_offset + 4] != b"PE\0\0":
            raise ValueError("PE 文件头损坏")
        if struct.unpack_from("<H", content, pe_offset + 4)[0] != 0x8664:
            raise ValueError("目标不是 x64 程序")
        optional_header = pe_offset + 24
        if struct.unpack_from("<H", content, optional_header)[0] != 0x20B:
            raise ValueError("目标不是 PE32+ 程序")
        if struct.unpack_from("<I", content, pe_offset + 8)[0] != EXPECTED_TIMESTAMP:
            raise ValueError("原生模块编译时间戳与目标版本不一致")
        if struct.unpack_from("<I", content, optional_header + 56)[0] != EXPECTED_SIZE_OF_IMAGE:
            raise ValueError("原生模块内存映像大小与目标版本不一致")
        self.content = content
        self.sections = []
        # 每个节头长 40 字节，记录节的内存 RVA 与原始文件范围。
        count = struct.unpack_from("<H", content, pe_offset + 6)[0]
        section_start = optional_header + struct.unpack_from("<H", content, pe_offset + 20)[0]
        for index in range(count):
            off = section_start + 40 * index
            if off + 40 > len(content):
                raise ValueError("节表超出文件大小")
            name = content[off:off + 8].split(b"\0")[0].decode("ascii", "replace")
            virtual_size, rva, raw_size, raw_offset = struct.unpack_from("<IIII", content, off + 8)
            if raw_offset + raw_size > len(content):
                raise ValueError(f"节 {name} 的数据不完整")
            self.sections.append((name, rva, virtual_size, raw_size, raw_offset))

    def read_rva(self, rva: int, size: int) -> bytes:
        """读取指定内存相对地址对应的文件字节；不会写入游戏文件。"""
        for name, start, _virtual_size, raw_size, off in self.sections:
            if start <= rva and rva + size <= start + raw_size:
                pos = off + rva - start
                return self.content[pos:pos + size]
        raise ValueError(f"地址 0x{rva:08X} 不在可读取的 PE 节中")

    def code_section(self):
        """返回原生代码节，便于限定调用点扫描只处理 .text。"""
        for name, start, _virtual_size, raw_size, off in self.sections:
            if name == ".text":
                return start, self.content[off:off + raw_size]
        raise ValueError("没有找到 .text 代码节")


def check_operations(pe: PortableExecutable) -> None:
    """逐项核验读取偏移与置位掩码，防止把按钮编号猜成技能编号。"""
    print("[原生操作] 按键 逻辑编号 记录偏移 置位掩码")
    for name, logical_id, check_rva, set_rva, bit in OPERATIONS:
        # 原版的检查为 cmp BYTE PTR [rax+偏移], 0；
        # 记录大小 24 字节，所以输入编号对应偏移 logical_id * 24。
        check = pe.read_rva(check_rva, 7)
        if check[:2] != b"\x80\xB8":
            raise ValueError(f"{name} 的检查指令不符合预期")
        offset = struct.unpack_from("<I", check, 2)[0]
        if offset != logical_id * 24 or check[6] != 0:
            raise ValueError(f"{name} 的逻辑操作偏移不符合记录结构")
        # 原版的置位指令为 or DWORD PTR [rbx+4], 立即数。
        # 这证明操作位由游戏自己计算，而不是由本工具建立虚拟手柄映射。
        instruction = pe.read_rva(set_rva, 7)
        if instruction[:3] != b"\x81\x4B\x04":
            raise ValueError(f"{name} 的操作位设置指令不符合预期")
        actual_bit = struct.unpack_from("<I", instruction, 3)[0]
        if actual_bit != bit:
            raise ValueError(f"{name} 的原生操作位发生变化")
        print(f"[确认] {name:<2} {logical_id:>2} 0x{offset:03X} 0x{bit:08X}")


def find_direct_callers(pe: PortableExecutable, target_rva: int) -> list[int]:
    """查找指向同一游戏原生函数的直接 call 指令，供人工审阅调用场景。"""
    start_rva, code = pe.code_section()
    results = []
    # x86-64 的 E8 后面是有符号 32 位相对位移。目标地址为“下一条指令地址 + 位移”。
    # 这种原始字节扫描是候选查询，不是完整反汇编：遇到指令中的数据也可能误报。
    # 因此输出只称为候选，后续必须对照函数边界及汇编手工确认。
    for index in range(0, len(code) - 4):
        if code[index] != 0xE8:
            continue
        delta = struct.unpack_from("<i", code, index + 1)[0]
        origin = start_rva + index
        if origin + 5 + delta == target_rva:
            results.append(origin)
    return results


def main() -> int:
    """从命令行读取用户自己提供的游戏文件，打印静态核验结果。"""
    if len(sys.argv) != 2:
        print("用法：python audit_native_inputs.py 路径\\GameNative.dll")
        return 2
    try:
        path = pathlib.Path(sys.argv[1])
        content = path.read_bytes()
        if hashlib.sha256(content).hexdigest() != EXPECTED_SHA256:
            raise ValueError("游戏文件 SHA256 不一致，停止使用固定相对地址")
        pe = PortableExecutable(content)
        print("[确认] 游戏二进制版本完全匹配；以下内容为只读静态证据")
        for label, address, signature in EXACT_SIGNATURES:
            if pe.read_rva(address, len(signature)) != signature:
                raise ValueError(f"{label} 的机器指令发生变化")
            print(f"[确认] {label} GameNative+0x{address:06X}")
        check_operations(pe)
        callers = find_direct_callers(pe, 0x19DBC0)
        print(f"[调查] GameNative+0x19DBC0 的直接 call 候选：{len(callers)} 处")
        for address in callers:
            print(f"  GameNative+0x{address:06X}")
        print("[限定] 以上调用点同时包含战斗外的输入消费者，不能直接认定为招式分派")
        print("[限定] 未找到已验证的 LB+A/B 招式事件入口，不输出或修改游戏补丁")
        return 0
    except (OSError, ValueError, struct.error) as error:
        print(f"[失败] {error}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
