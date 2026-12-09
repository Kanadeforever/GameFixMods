#!/usr/bin/env python3
"""从 MIX 提取主菜单状态机，独立生成目标 BML，并测试 ASI 的实际差分函数。"""
import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib
import bml


def extract(path):
    """从原始 MIX 的目录定位 MAINMENU，不修改输入文件。"""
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
        if name.upper() == b'DATA\\FSM\\MAINMENU.BML\x00':
            assert flag in (0, 1)
            raw = data[offset:offset+stored]
            if flag == 1:
                decoder = zlib.decompressobj(-15)
                raw = decoder.decompress(raw) + decoder.flush()
                assert decoder.eof and not decoder.unused_data
            assert len(raw) == logical
            return raw
    raise ValueError('没有找到 MAINMENU.BML')


def expected(raw):
    """只绕过自动登录入口，保持首次存档、标题页、邀请检查和手动在线入口。"""
    tree = bml.decode(raw)
    assert bml.encode(tree) == raw
    flow, = [n for n in tree.children if dict(n.attrs).get('Name') == 'MainMenu']
    first, = [n for n in flow.children if n.name == 'State' and dict(n.attrs).get('Name') == 'GameProgressionFirstSave']
    label, = [n for n in flow.children if n.name == 'Label' and dict(n.attrs).get('Name') == 'GoToNotFirstTime']
    invite, = [n for n in flow.children if n.name == 'State' and dict(n.attrs).get('Name') == 'CheckInviteRequest']
    assert any(dict(n.attrs).get('Value') == 'NO_INVITE,MainMenu' for n in invite.children)
    assert dict(label.attrs)['StateName'] == 'LoginToOnlineService'
    label.attrs = [(k, 'CheckInviteRequest' if k == 'StateName' else v) for k,v in label.attrs]
    seen = set()
    for prop in first.children:
        attrs = dict(prop.attrs)
        if attrs.get('Name') == 'Transition':
            event, target = attrs['Value'].split(',')
            assert target == 'LoginToOnlineService' and event not in seen
            seen.add(event)
            prop.attrs = [(k, event+',CheckInviteRequest' if k == 'Value' else v) for k,v in prop.attrs]
    assert seen == {'PROCEED_MC','BACK_MC','DISABLED_MC','EMPTY_MC'}
    # 保留长度和节点数量：在已有空白文字节点内补齐缩短的字节。
    gap = len(raw)-len(bml.encode(tree))
    assert gap >= 0 and gap % 4 == 0
    blank = [n for n in flow.children if n.value is not None][-1]
    assert not blank.value.strip()
    blank.value += ' '*(gap//2)
    result = bml.encode(tree)
    assert len(result) == len(raw) and bml.decode(result) == tree
    assert result != raw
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
                        str(Path(__file__).with_name('test_online.c')), '-o', str(exe)], check=True)
        for sample in args.mix:
            raw = extract(sample)
            target = expected(raw)
            original, reference = folder/'original.bml', folder/'expected.bml'
            original.write_bytes(raw)
            reference.write_bytes(target)
            subprocess.run([str(exe), str(original), str(reference)], check=True)
            print(f'[通过] {sample.name}：{len(raw)} 字节等长重编码；首次存档与已有存档的登录入口已改道；C 补丁逐字节一致。')


if __name__ == '__main__':
    main()
