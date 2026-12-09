#!/usr/bin/env python3
"""用用户提供的 MIX 验证内存补丁，不写入输入文件。需要 Python 3 和可用的 C 编译器。"""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib


def extract(path):
    """读取 MIX 目录，仅解压目标文件；其他载荷不参与测试。"""
    data = path.read_bytes()
    version, count, pos = struct.unpack_from('<III', data)
    assert version == 1
    for _ in range(count):
        length, = struct.unpack_from('<I', data, pos)
        pos += 4
        name = bytes(c ^ ((i * 0x3a) & 255) for i, c in enumerate(data[pos:pos+length]))
        pos += length
        offset, size, logical, flag, _ = struct.unpack_from('<IIIHQ', data, pos)
        pos += 22
        if name.upper() == b'DATA\\DB_NETCONFIG.BML\x00':
            assert flag == 1 and logical == 3840
            # 限制输出大小模拟一次完整的 BML 解压；要求原始流正确结束。
            decoder = zlib.decompressobj(-15)
            result = decoder.decompress(data[offset:offset+size], logical)
            assert len(result) == logical and decoder.eof and not decoder.unused_data and not decoder.unconsumed_tail
            return result
    raise ValueError('没有找到目标 BML')


def expected(raw):
    """独立按 BML 树结构定位四个字段，不复用 C 补丁中的固定偏移。"""
    out = bytearray(raw)
    changes = {'UdpEnabled': ('TRUE', 'FALSE'), 'TcpEnabled': ('TRUE', 'FALSE'),
               'DeadTime': ('5.0', '0.1'), 'ResendFactor': ('3', '0')}
    seen = set()

    def text_at(pos):
        size, = struct.unpack_from('<I', raw, pos)
        return raw[pos+4:pos+4+size].decode('utf-16le').rstrip('\0'), size

    def visit(pos):
        zero, header, size, kind, vo, ac, ao, cc, co = struct.unpack_from('<9I', raw, pos)
        assert zero == 0 and header == 36 and kind in (1, 3)
        name, _ = text_at(pos+header)
        if name in changes:
            # 目标元素仅有一个 text 子节点。验证旧值和字符串容量后生成独立预期结果。
            assert name not in seen and cc == 1 and not ac
            child = pos+co
            assert text_at(child+36)[0] == 'text'
            value_offset = child+struct.unpack_from('<I', raw, child+16)[0]
            old, capacity = text_at(value_offset)
            before, after = changes[name]
            assert old == before
            value = (after+'\0').encode('utf-16le')
            assert len(value) <= capacity
            out[value_offset+4:value_offset+4+capacity] = value.ljust(capacity, b'\0')
            seen.add(name)
        child = pos+co
        for _ in range(cc):
            child = visit(child)
        return pos+size

    assert visit(12) == len(raw) and seen == set(changes)
    return bytes(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mix', nargs='+', type=Path, help='原始配置未改动的 MIX 样本')
    parser.add_argument('--cc', default=os.environ.get('CC', 'gcc'), help='本机 C 编译器')
    args = parser.parse_args()
    # 用本机可执行程序调用发行版实际使用的 C 函数，不需要 Windows 游戏环境。
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work)
        exe = folder/'verify.exe'
        subprocess.run([args.cc, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', str(Path(__file__).with_name('test_netconfig.c')), '-o', str(exe)], check=True)
        for sample in args.mix:
            raw = extract(sample)
            target = expected(raw)
            original, reference = folder/'original.bml', folder/'expected.bml'
            original.write_bytes(raw)
            reference.write_bytes(target)
            subprocess.run([str(exe), str(original), str(reference)], check=True)
            print(f'[通过] {sample.name}：{len(raw)} 字节，{sum(a!=b for a,b in zip(raw,target))} 个字节变化；原始压缩流解压正常。')


if __name__ == '__main__':
    main()
