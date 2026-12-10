#!/usr/bin/env python3
"""核对用户本地 WRC3 V1.0 EXE/DLL 是否与当前逆向签名一致。"""
from pathlib import Path
import argparse
import hashlib
import struct


class PEImage:
    """读取 PE32 头和节表，并提供 RVA 到文件偏移的转换。"""
    def __init__(self, path):
        self.path = Path(path)
        self.data = self.path.read_bytes()
        if self.data[:2] != b'MZ':
            raise ValueError(f'{self.path.name} 不是 MZ 文件')
        self.pe = struct.unpack_from('<I', self.data, 0x3C)[0]
        if self.data[self.pe:self.pe + 4] != b'PE\0\0':
            raise ValueError(f'{self.path.name} PE 签名无效')
        self.machine, self.section_count, _, _, _, optional_size, _ = struct.unpack_from(
            '<HHIIIHH', self.data, self.pe + 4)
        self.optional = self.pe + 24
        if struct.unpack_from('<H', self.data, self.optional)[0] != 0x10B:
            raise ValueError(f'{self.path.name} 不是 PE32')
        self.image_base = struct.unpack_from('<I', self.data, self.optional + 28)[0]
        self.image_size = struct.unpack_from('<I', self.data, self.optional + 56)[0]
        self.sections = []
        table = self.optional + optional_size
        for index in range(self.section_count):
            offset = table + index * 40
            name = self.data[offset:offset + 8].split(b'\0', 1)[0].decode('ascii', 'replace')
            virtual_size, virtual_address, raw_size, raw_offset = struct.unpack_from(
                '<IIII', self.data, offset + 8)
            self.sections.append((name, virtual_address, max(virtual_size, raw_size), raw_size, raw_offset))

    def offset(self, rva):
        for _, va, span, raw_size, raw in self.sections:
            if va <= rva < va + span and rva - va < raw_size:
                return raw + rva - va
        raise ValueError(f'{self.path.name} RVA 0x{rva:X} 不在可读取节内')

    def at(self, rva, length):
        offset = self.offset(rva)
        return self.data[offset:offset + length]


def verify_exe(path):
    image = PEImage(path)
    expected = bytes.fromhex(
        '8B 4C 24 04 68 C0 40 02 01 FF 15 4C D1 DC 00 85 C0 '
        '0F 94 C0 08 05 10 2B 02 01 B0 01 C3')
    if image.machine != 0x14C or image.image_base != 0x400000 or image.image_size != 0x1086000:
        raise ValueError('WRC3.exe 架构、基址或映像大小不匹配')
    if image.at(0x3820, len(expected)) != expected:
        raise ValueError('DATA.MIX 修改标志回调签名不匹配')
    print('[通过] WRC3.exe：x86、固定基址、映像大小及 DATA.MIX 回调签名匹配')
    print('[信息] DATA.MIX 标志写入点 RVA：0x3834')
    bml_context = bytes.fromhex(
        '8B 87 20 21 00 00 8B 8F 1C 21 00 00 8B 16 8B 52 60 83 C4 0C '
        '6A 01 50 51 8B CE FF D2 8B CF E8 54 D4 FF FF 8B 06 8B 50 04')
    bml_entry = bytes.fromhex(
        '56 8B F1 8B 86 1C 21 00 00 8B 48 08 57 8D 78 0C')
    bml_call = bytes.fromhex('E8 54 D4 FF FF')
    if image.at(0x7D0929, len(bml_context)) != bml_context:
        raise ValueError('BML 节点构建调用上下文签名不匹配')
    if image.at(0x7CDDA0, len(bml_entry)) != bml_entry:
        raise ValueError('BML 节点构建函数入口签名不匹配')
    if image.at(0x7D0947, len(bml_call)) != bml_call:
        raise ValueError('BML 节点构建 CALL 指令不匹配')
    print('[通过] BML 资源构建钩子：调用上下文、函数入口及 CALL 位移匹配')
    print('[信息] BML 函数 RVA：0x7CDDA0；CALL RVA：0x7D0947')
    print('[SHA256]', hashlib.sha256(image.data).hexdigest())


def verify_launcher(path):
    image = PEImage(path)
    resolution = bytes.fromhex(
        'C6 45 F2 01 81 F9 80 07 00 00 77 0B C6 45 F3 00 '
        '3D B0 04 00 00 76 04 C6 45 F3 01 81 F9 80 02 00 '
        '00 72 0B 3D E0 01 00 00 72 04 32 DB')
    show = bytes.fromhex('55 8B EC B8 7C 43 00 00 E8 63 52 13 00')
    if image.machine != 0x14C or image.image_base != 0x10000000 or image.image_size != 0xE99000:
        raise ValueError('LauncherDialogDLL.dll 架构、基址或映像大小不匹配')
    if image.at(0x198B9, len(resolution)) != resolution:
        raise ValueError('分辨率过滤代码签名不匹配')
    if image.at(0xE9B0, len(show)) != show:
        raise ValueError('ShowConfigurationDialog 导出签名不匹配')
    print('[通过] LauncherDialogDLL.dll：x86、映像大小、分辨率过滤及启动器入口匹配')
    print('[信息] 分辨率过滤 RVA：0x198B9；启动器入口 RVA：0xE9B0')
    print('[SHA256]', hashlib.sha256(image.data).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='验证 WRC3QOL 当前支持的游戏二进制版本')
    parser.add_argument('exe', help='WRC3.exe 路径')
    parser.add_argument('launcher', help='LauncherDialogDLL.dll 路径')
    args = parser.parse_args()
    verify_exe(args.exe)
    verify_launcher(args.launcher)
