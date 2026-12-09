#!/usr/bin/env python3
"""从 MIX 提取启动状态机，独立生成目标 BML，并测试 ASI 的实际差分函数。"""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
import bml


def extract(path):
    """从原始 MIX 的目录定位 INITPHASE，不修改输入文件。"""
    data = path.read_bytes()
    version, count, pos = struct.unpack_from('<III', data)
    assert version == 1
    for _ in range(count):
        length, = struct.unpack_from('<I', data, pos)
        pos += 4
        name = bytes(c ^ ((i * 0x3a) & 255) for i, c in enumerate(data[pos:pos+length]))
        pos += length
        offset, stored, logical, flag, _ = struct.unpack_from('<IIIHQ', data, pos)
        pos += 22
        if name.upper() == b'DATA\\FSM\\INITPHASE.BML\x00':
            assert flag in (0, 1)
            raw = data[offset:offset+stored]
            if flag == 1:
                decoder = zlib.decompressobj(-15)
                raw = decoder.decompress(raw) + decoder.flush()
                assert decoder.eof and not decoder.unused_data
            assert len(raw) == logical == 10792
            return raw
    raise ValueError('没有找到 INITPHASE.BML')


def expected(raw):
    """独立修改 BML 树，重算所有长度与偏移，不使用 ASI 内的固定差分表。"""
    tree = bml.decode(raw)
    assert bml.encode(tree) == raw
    assert tree.name == 'FSMList'
    flow, = [n for n in tree.children if dict(n.attrs).get('Name') == 'InitFlow']
    changes = {
        ('PostLegals', 'Transition'): ('INIT_PHASE_POST_LEGALS,BigbenVideo', 'INIT_PHASE_POST_LEGALS,PreIntro'),
        ('PreIntro', 'Transition'): ('INIT_PHASE_PRE_INTRO,IntroVideo', 'INIT_PHASE_PRE_INTRO,AutosaveWarning'),
        ('Legals', 'AutoSkipTimeMillis'): ('3000', '1'),
        ('AutosaveWarning', 'AutoSkipTimeMillis'): ('7000', '1'),
    }
    seen = set()
    for state in flow.children:
        if state.name != 'State':
            continue
        state_name = dict(state.attrs)['Name']
        for prop in state.children:
            attrs = dict(prop.attrs)
            key = (state_name, attrs.get('Name'))
            if key in changes:
                before, after = changes[key]
                assert key not in seen and attrs['Value'] == before
                prop.attrs = [('Name', key[1]), ('Value', after)]
                seen.add(key)
    assert seen == set(changes)
    # 保留完整文件长度，在已存在的纯空白文本节点内补足对齐差值。
    gap = len(raw) - len(bml.encode(tree))
    assert gap >= 0 and gap % 4 == 0
    whitespace = [n for n in flow.children if n.value is not None][-1]
    assert not whitespace.value.strip()
    whitespace.value += ' ' * (gap // 2)
    result = bml.encode(tree)
    assert len(result) == len(raw) and bml.decode(result) == tree
    # 顺着唯一的正常转移路径确认初始化状态完整，四段视频不可达。
    states = {dict(n.attrs)['Name']: n for n in flow.children if n.name == 'State'}
    current = 'PreLegals'
    visited = []
    while current != 'EXIT_PROCEED':
        assert current not in visited
        visited.append(current)
        node = states[current]
        transitions = [dict(p.attrs)['Value'].split(',') for p in node.children
                       if dict(p.attrs).get('Name') == 'Transition']
        assert len(transitions) == 1 and len(transitions[0]) == 2
        current = transitions[0][1]
    assert visited == ['PreLegals', 'Legals', 'PostLegals', 'PreIntro', 'AutosaveWarning',
                       'PostIntroLoadingOpen', 'PostIntro', 'PostIntroLoadingClose']
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mix', nargs='+', type=Path)
    parser.add_argument('--cc', default=os.environ.get('CC', 'gcc'))
    args = parser.parse_args()
    # 通过本机 C 编译器运行真正的补丁函数，输入只从用户样本提取。
    with tempfile.TemporaryDirectory() as work:
        folder = Path(work)
        exe = folder/'verify.exe'
        subprocess.run([args.cc, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                        str(Path(__file__).with_name('test_intro.c')), '-o', str(exe)], check=True)
        for sample in args.mix:
            raw = extract(sample)
            target = expected(raw)
            original, reference = folder/'original.bml', folder/'expected.bml'
            original.write_bytes(raw)
            reference.write_bytes(target)
            subprocess.run([str(exe), str(original), str(reference)], check=True)
            print(f'[通过] {sample.name}：{len(raw)} 字节等长重编码；初始化状态保留；视频不可达；C 补丁逐字节一致。')


if __name__ == '__main__':
    main()
