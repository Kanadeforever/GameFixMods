#!/usr/bin/env python3
"""使用 Linux 上的 Clang/LLD 交叉生成 x86 ASI，无需 Windows SDK。"""
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / '.build'
SRC = ROOT / 'source/src/main.c'
OUT = ROOT / 'release/WRC4QOL.asi'
# x86 stdcall 的符号名带栈参数字节数，系统 DLL 导出名则不带装饰。
APIS = {'GetModuleHandleW':4, 'GetProcAddress':8, 'VirtualProtect':16,
        'FlushInstructionCache':12, 'GetCurrentProcess':0,
        'GetModuleFileNameW':12, 'CreateFileW':28, 'WriteFile':20, 'CloseHandle':4, 'GetPrivateProfileIntW':16,
        'DeleteFileW':4, 'GetProcessHeap':0, 'HeapAlloc':12, 'HeapFree':12}

def run(*args):
    """任何编译或链接错误都立即停止，不发布失败产物。"""
    subprocess.run(args, check=True, cwd=ROOT)

def repair_imports(path):
    """只遍历 PE 导入表，去掉导入名的 stdcall 装饰，不改变 IAT 或机器代码。"""
    b = bytearray(path.read_bytes())
    u16 = lambda p: struct.unpack_from('<H', b, p)[0]
    u32 = lambda p: struct.unpack_from('<I', b, p)[0]
    pe = u32(0x3c)
    assert b[pe:pe+4] == b'PE\0\0' and u16(pe+4) == 0x14c
    opt = pe+24
    sections = opt+u16(pe+20)
    def offset(rva):
        for i in range(u16(pe+6)):
            s = sections+i*40
            va, size, raw = u32(s+12),u32(s+16),u32(s+20)
            if va <= rva < va+size:
                return raw+rva-va
        raise ValueError(f'无效 RVA: {rva:x}')
    def string(pos):
        return bytes(b[pos:b.index(0,pos)]).decode('ascii')
    desc = offset(u32(opt+104))
    found=set()
    while u32(desc) or u32(desc+12):
        assert string(offset(u32(desc+12))).lower() == 'kernel32.dll'
        thunk = offset(u32(desc) or u32(desc+16))
        while u32(thunk):
            pos = offset(u32(thunk))+2
            old=string(pos)
            name=old.lstrip('_').split('@')[0]
            assert name in APIS and name not in found
            assert old in (name, f'_{name}@{APIS[name]}', f'{name}@{APIS[name]}')
            b[pos:pos+len(old)] = name.encode()+b'\0'*(len(old)-len(name))
            found.add(name)
            thunk += 4
        desc += 20
    assert found == set(APIS), found
    path.write_bytes(b)

if __name__ == '__main__':
    BUILD.mkdir(exist_ok=True)
    OUT.parent.mkdir(exist_ok=True)
    definition=BUILD/'kernel32.def'
    definition.write_text('LIBRARY KERNEL32.dll\nEXPORTS\n'+''.join(f'_{n}@{a}\n' for n,a in APIS.items()),encoding='ascii')
    run('clang','--target=i686-pc-windows-msvc','-DWRC4_CROSS','-fshort-wchar','-fno-stack-protector','-fno-builtin','-fms-extensions','-O2','-c',str(SRC),'-o',str(BUILD/'main.obj'))
    run('lld-link','/lib',f'/def:{definition}','/machine:x86',f'/out:{BUILD / "kernel32.lib"}')
    temp=BUILD/'WRC4QOL.asi'
    run('lld-link','/dll','/machine:x86','/entry:DllMain@12','/nodefaultlib',f'/out:{temp}',str(BUILD/'main.obj'),str(BUILD/'kernel32.lib'))
    repair_imports(temp)
    OUT.write_bytes(temp.read_bytes())
    # 发行配置与源码模板一致，不需要手工补充。
    (OUT.parent / 'WRC4QOL.ini').write_bytes((SRC.parent.parent / 'config/WRC4QOL.ini').read_bytes())
    # 成功发布后只清除本工具生成的临时对象，不删除其他构建任务的文件。
    for name in ('main.obj', 'kernel32.def', 'kernel32.lib', 'WRC4QOL.asi', 'WRC4QOL.lib'):
        (BUILD / name).unlink(missing_ok=True)
    print('x86 ASI 构建完成，系统导入表已验证。')
