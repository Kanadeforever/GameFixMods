#!/usr/bin/env python3
"""使用 Clang/LLD 交叉构建 x86 ASI，不依赖 Windows SDK。"""
from pathlib import Path
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / '.build' / 'WRC3QOL'
SOURCE = ROOT / 'source' / 'src' / 'main.c'
OUTPUT = ROOT / 'release' / 'WRC3QOL.asi'
APIS = {
    'GetModuleHandleW': 4,
    'GetProcAddress': 8,
    'VirtualProtect': 16,
    'VirtualAlloc': 16,
    'FlushInstructionCache': 12,
    'GetCurrentProcess': 0,
    'GetModuleFileNameW': 12,
    'CreateFileW': 28,
    'WriteFile': 20,
    'CloseHandle': 4,
    'GetPrivateProfileIntW': 16,
    'GetPrivateProfileSectionW': 16,
    'GetProcessHeap': 0,
    'HeapAlloc': 12,
    'HeapFree': 12,
    'DeleteFileW': 4,
    'InterlockedIncrement': 4,
    'InterlockedExchange': 8,
    'InterlockedCompareExchange': 12,
}


def run(*arguments):
    """执行构建命令；任一命令失败都立即终止，避免发布不完整文件。"""
    subprocess.run(arguments, check=True, cwd=ROOT)


def repair_import_names(path):
    """去掉 COFF 导入名中的 stdcall 装饰，保持 IAT 和机器代码不变。"""
    data = bytearray(path.read_bytes())
    u16 = lambda offset: struct.unpack_from('<H', data, offset)[0]
    u32 = lambda offset: struct.unpack_from('<I', data, offset)[0]
    pe = u32(0x3C)
    assert data[pe:pe + 4] == b'PE\0\0' and u16(pe + 4) == 0x14C
    optional = pe + 24
    section_table = optional + u16(pe + 20)

    def rva_to_offset(rva):
        for index in range(u16(pe + 6)):
            section = section_table + index * 40
            virtual_address = u32(section + 12)
            raw_size = u32(section + 16)
            raw_offset = u32(section + 20)
            if virtual_address <= rva < virtual_address + raw_size:
                return raw_offset + rva - virtual_address
        raise ValueError(f'无效 RVA：{rva:08X}')

    def read_ascii(offset):
        end = data.index(0, offset)
        return bytes(data[offset:end]).decode('ascii')

    descriptor = rva_to_offset(u32(optional + 104))
    found = set()
    while u32(descriptor) or u32(descriptor + 12):
        library = read_ascii(rva_to_offset(u32(descriptor + 12)))
        if library.lower() != 'kernel32.dll':
            raise ValueError(f'出现未预期的导入库：{library}')
        thunk = rva_to_offset(u32(descriptor) or u32(descriptor + 16))
        while u32(thunk):
            name_offset = rva_to_offset(u32(thunk)) + 2
            old_name = read_ascii(name_offset)
            clean_name = old_name.lstrip('_').split('@')[0]
            if clean_name not in APIS or clean_name in found:
                raise ValueError(f'未预期的导入函数：{old_name}')
            if old_name not in (clean_name, f'_{clean_name}@{APIS[clean_name]}',
                                f'{clean_name}@{APIS[clean_name]}'):
                raise ValueError(f'导入装饰不匹配：{old_name}')
            replacement = clean_name.encode('ascii') + b'\0' * (len(old_name) - len(clean_name))
            data[name_offset:name_offset + len(old_name) + 1] = replacement + b'\0'
            found.add(clean_name)
            thunk += 4
        descriptor += 20
    if found != set(APIS):
        raise ValueError(f'导入表不完整：{sorted(set(APIS) - found)}')
    path.write_bytes(data)


if __name__ == '__main__':
    BUILD.mkdir(parents=True, exist_ok=True)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    definition = BUILD / 'kernel32.def'
    definition.write_text(
        'LIBRARY KERNEL32.dll\nEXPORTS\n' +
        ''.join(f'_{name}@{size}\n' for name, size in APIS.items()),
        encoding='ascii', newline='\n')
    object_file = BUILD / 'main.obj'
    import_library = BUILD / 'kernel32.lib'
    temporary = BUILD / 'WRC3QOL.asi'
    run('clang', '--target=i686-pc-windows-msvc', '-DWRC3_CROSS', '-fshort-wchar',
        '-fno-stack-protector', '-fno-builtin', '-fms-extensions', '-O2', '-Wall', '-Wextra',
        '-c', str(SOURCE), '-o', str(object_file))
    run('lld-link', '/lib', f'/def:{definition}', '/machine:x86', f'/out:{import_library}')
    run('lld-link', '/dll', '/machine:x86', '/entry:DllMain@12', '/nodefaultlib',
        f'/out:{temporary}', str(object_file), str(import_library))
    repair_import_names(temporary)
    OUTPUT.write_bytes(temporary.read_bytes())
    (OUTPUT.parent / 'WRC3QOL.ini').write_bytes(
        (ROOT / 'source' / 'config' / 'WRC3QOL.ini').read_bytes())
    for generated in (object_file, import_library, definition, temporary,
                      BUILD / 'WRC3QOL.lib'):
        generated.unlink(missing_ok=True)
    print('WRC3QOL x86 ASI 构建完成，导入表验证通过。')
