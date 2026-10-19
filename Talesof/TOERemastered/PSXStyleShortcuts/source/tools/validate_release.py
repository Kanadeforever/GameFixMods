"""检查本项目发行 DLL 和可选游戏原生 DLL 的基本安全条件。

使用方式：
    python validate_release.py 路径\\version.dll [路径\\GameNative.dll]

本工具只读取文件，不修改游戏。没有安装 pefile 等依赖也可以运行。
"""

import hashlib
import pathlib
import struct
import sys


# 预先核对的目标二进制信息来自用户提供的游戏文件，禁止在版本变化时猜测地址。
TARGET_SHA256 = "6488be2ce5ecc1dc9fc0216aa2462ec9aeba7a464468d5fd61ad3c2a8356849b"
TARGET_STAMP = 0x6AA025F0
TARGET_IMAGE_SIZE = 0x01322000
CALL_RVA = 0x57787
CALL_BYTES = bytes.fromhex("FF 15 EB 87 80 00")
# 本工具同时观察游戏已经注册的摇杆回调与向量回调；
# 以下指令确认这些回调槽位存在，不涉及外部手柄 API。
STICK_CALL_RVA = 0x577B1
STICK_CALL_BYTES = bytes.fromhex("FF 15 B9 87 80 00")
VECTOR_CALL_RVA = 0x5D5BB
VECTOR_CALL_BYTES = bytes.fromhex("FF 15 8F 29 80 00")
VERSION_REQUIRED_EXPORTS = {
    "GetFileVersionInfoA", "GetFileVersionInfoW",
    "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeW",
    "GetFileVersionInfoExA", "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW",
    "VerQueryValueA", "VerQueryValueW",
}


def get_pe_headers(content: bytes):
    """读取 DOS 和 PE 文件头，避免依赖外部解析库。"""
    if len(content) < 512 or content[:2] != b"MZ":
        raise ValueError("文件不是有效的 DOS/PE 头")
    pe_offset = struct.unpack_from("<I", content, 0x3C)[0]
    if pe_offset + 0xF8 > len(content) or content[pe_offset:pe_offset + 4] != b"PE\0\0":
        raise ValueError("PE 签名或文件长度错误")
    machine = struct.unpack_from("<H", content, pe_offset + 4)[0]
    stamp = struct.unpack_from("<I", content, pe_offset + 8)[0]
    optional = pe_offset + 24
    image_size = struct.unpack_from("<I", content, optional + 56)[0]
    return machine, stamp, image_size, optional


def check_version_dll(path: pathlib.Path):
    """检查补丁架构和导出函数名称，阻止将错误架构的 DLL 打包发行。"""
    content = path.read_bytes()
    machine, _stamp, _image_size, _optional = get_pe_headers(content)
    if machine != 0x8664:
        raise ValueError("补丁不是 Windows x64 DLL")
    if not all(name.encode("ascii") in content for name in VERSION_REQUIRED_EXPORTS):
        raise ValueError("补丁缺少 UnityPlayer.dll 所需的 Version API 导出名称")
    if b"KERNEL32.dll" not in content and b"kernel32.dll" not in content:
        raise ValueError("补丁未正确链接系统内核 API")
    # 判断实际导入表是否出现其他手柄接口，不能扫描普通日志字符串，
    # 因为日志为了说明禁用原则也会包含 XInput 等名称。
    import_rva = struct.unpack_from("<I", content, _optional + 120)[0]
    sections = struct.unpack_from("<H", content, struct.unpack_from("<I", content, 0x3C)[0] + 6)[0]
    first_section = _optional + struct.unpack_from("<H", content, struct.unpack_from("<I", content, 0x3C)[0] + 20)[0]

    def file_offset(rva):
        # PE 文件中 RVA 是装载后的相对地址，需要减去节 RVA 再加文件偏移。
        for i in range(sections):
            pos = first_section + i * 40
            size = struct.unpack_from("<I", content, pos + 8)[0]
            addr = struct.unpack_from("<I", content, pos + 12)[0]
            raw_size = struct.unpack_from("<I", content, pos + 16)[0]
            raw = struct.unpack_from("<I", content, pos + 20)[0]
            if addr <= rva < addr + max(size, raw_size):
                return raw + rva - addr
        raise ValueError("无法定位 DLL 导入表所在文件节")

    if not import_rva:
        raise ValueError("DLL 没有系统 API 导入表")
    entry = file_offset(import_rva)
    dll_names = []
    for _ in range(32):
        if entry + 20 > len(content):
            raise ValueError("DLL 导入表长度不完整")
        descriptor = struct.unpack_from("<IIIII", content, entry)
        if not any(descriptor):
            break
        name = file_offset(descriptor[3])
        end = content.find(b"\0", name)
        if end == -1:
            raise ValueError("DLL 导入的库名称未正确终止")
        dll_names.append(content[name:end].decode("ascii").lower())
        entry += 20
    if set(dll_names) != {"kernel32.dll"}:
        raise ValueError(f"存在不允许的外部 DLL 导入：{dll_names}")
    print(f"[通过] Windows x64 代理 DLL：{path.name}，{len(content)} 字节")
    print("[通过] 只导入 Kernel32；未链接任何外部手柄读取接口")
    print("[通过] 已包含所需的十种系统 Version API 导出名称")
    print(f"[信息] DLL SHA256：{hashlib.sha256(content).hexdigest()}")


def check_game_native(path: pathlib.Path):
    """核对游戏 PE 头、原生输入指令和整体哈希；任何一项变化都应停止安装。"""
    content = path.read_bytes()
    machine, stamp, image_size, _optional = get_pe_headers(content)
    if machine != 0x8664 or stamp != TARGET_STAMP or image_size != TARGET_IMAGE_SIZE:
        raise ValueError("GameNative.dll 的编译信息不是已确认的版本")
    # 原生文件 .text 在内存中的 RVA 与磁盘偏移不同；本版该段 RVA=0x1000，raw=0x400。
    file_offset = CALL_RVA - 0x1000 + 0x400
    if content[file_offset:file_offset + len(CALL_BYTES)] != CALL_BYTES:
        raise ValueError("原生输入调用指令与已确认签名不匹配")
    for rva, signature, label in (
        (STICK_CALL_RVA, STICK_CALL_BYTES, "Unity 摇杆回调"),
        (VECTOR_CALL_RVA, VECTOR_CALL_BYTES, "Unity 向量回调"),
    ):
        offset = rva - 0x1000 + 0x400
        if content[offset:offset + len(signature)] != signature:
            raise ValueError(f"{label} 的原生调用指令与已确认签名不匹配")
    digest = hashlib.sha256(content).hexdigest()
    if digest != TARGET_SHA256:
        raise ValueError("GameNative.dll SHA256 不匹配，不应继续使用固定地址补丁")
    print("[通过] 游戏原生 DLL 哈希、PE 元数据和输入回调签名均一致")


def main():
    """按命令行给定的文件路径执行只读验证。"""
    if len(sys.argv) not in (2, 3):
        print("用法：python validate_release.py 路径\\version.dll [路径\\GameNative.dll]")
        return 2
    try:
        check_version_dll(pathlib.Path(sys.argv[1]))
        if len(sys.argv) == 3:
            check_game_native(pathlib.Path(sys.argv[2]))
        print("[结果] 静态检查通过。运行时行为还需要 Windows 实机测试。")
        return 0
    except (OSError, ValueError, struct.error) as exc:
        print(f"[失败] {exc}")
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
