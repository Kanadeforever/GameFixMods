"""读取 Milestone MIX v1，并仅替换指定载荷。"""
import struct
import zlib
from pathlib import PureWindowsPath
from bml import check


def parse_mix(data):
    # 头部和目录使用小端序；目录名按字节异或，载荷采用原始 DEFLATE 或不压缩。
    version, count, index = struct.unpack_from('<III', data)
    check(version == 1 and 32 <= index <= len(data), '不支持的 MIX 头')
    pos = index
    entries = {}
    for _ in range(count):
        length, = struct.unpack_from('<I', data, pos)
        pos += 4
        encoded = data[pos:pos + length]
        pos += length
        name_bytes = bytes(c ^ ((i * 0x3A) & 255) for i, c in enumerate(encoded))
        check(name_bytes.endswith(b'\0'), '名称终止符缺失')
        name = name_bytes[:-1].decode('ascii')
        path = PureWindowsPath(name)
        check(not path.anchor and all(p not in ('..', '.', '') and ':' not in p for p in path.parts), '不安全的封包路径')
        fields = struct.unpack_from('<IIIHQ', data, pos)
        pos += 22
        offset, size, logical, flag, metadata = fields
        check(name not in entries and flag in (0, 1, 256), '重复目录或未知标志')
        check(not size or 32 <= offset <= offset + size <= index, '载荷越界')
        stored = data[offset:offset + size]
        if flag == 256:
            check(size == 0 and offset == 0, '未知特殊目录项')
            raw = None
        elif flag == 1 and size:
            decoder = zlib.decompressobj(-15)
            raw = decoder.decompress(stored) + decoder.flush()
            check(decoder.eof and not decoder.unused_data and len(raw) == logical, '压缩载荷错误')
        else:
            raw = stored
            check(len(raw) == logical, '载荷长度错误')
        entries[name] = (encoded, fields, raw)
    return entries, index, pos


def replace(data, changes):
    entries, index, end = parse_mix(data)
    check(changes.keys() <= entries.keys(), '存在未知文件名')
    changes = {n: raw for n, raw in changes.items() if raw != entries[n][2]}
    if not changes:
        return data
    payload = bytearray(data[:index])
    # 原版样本的非空载荷和目录均按 16 字节对齐；保留这一布局约束。
    aligned = index % 16 == 0 and all(f[0] % 16 == 0 for _, f, _ in entries.values() if f[1])
    directory = bytearray()
    for name, (encoded, fields, raw) in entries.items():
        offset, size, logical, flag, metadata = fields
        if name in changes:
            check(raw is not None, '不能替换特殊空载荷目录项')
            new = changes[name]
            if flag == 1:
                c = zlib.compressobj(9, zlib.DEFLATED, -15)
                stored = c.compress(new) + c.flush()
            else:
                stored = new
            # 新载荷放在原数据区末尾；不覆盖或移动任何旧载荷，避免影响其他目录项。
            if aligned:
                payload.extend(bytes(-len(payload) % 16))
            offset = len(payload)
            size, logical = len(stored), len(new)
            payload.extend(stored)
        directory += struct.pack('<I', len(encoded)) + encoded + struct.pack('<IIIHQ', offset, size, logical, flag, metadata)
    # 目录同样遵循模板的对齐；不移动任何旧载荷。
    if aligned:
        payload.extend(bytes(-len(payload) % 16))
    # 只更新目录起点；原目录顺序、时间戳、特殊项和未知尾部保持原样。
    struct.pack_into('<I', payload, 8, len(payload))
    result = bytes(payload + directory + data[end:])
    verified, _, tail = parse_mix(result)
    check(list(verified) == list(entries) and result[tail:] == data[end:], '目录或尾部验证失败')
    for n, (_, fields, raw) in entries.items():
        check(verified[n][2] == changes.get(n, raw), '载荷验证失败：' + n)
        check(verified[n][1][3:] == fields[3:], '标志或时间戳改变：' + n)
        if n not in changes:
            check(verified[n][1] == fields, '非目标目录项改变：' + n)
    return result


def rebuild(data, changes):
    """按原始物理顺序重建数据区，保留目录顺序、标志、时间戳及未知尾部。"""
    entries, index, end = parse_mix(data)
    check(changes.keys() <= entries.keys(), '存在未知文件名')
    # 特殊项不参加数据区重建；空文件排在同偏移非空文件之前，避免误判重叠。
    physical = sorted((f[0], f[1], n) for n, (_, f, raw) in entries.items() if raw is not None)
    aligned = index % 16 == 0 and all(o % 16 == 0 for o, size, _ in physical if size)
    payload = bytearray(data[:32])
    fields_out = {}
    cursor = 32

    def append_gap(old_end, next_offset):
        # 原版载荷按 16 字节对齐，间隔可能另有完整的填充块；保留其数量。
        # 若模板未使用统一对齐，则原样复制间隔，不猜测未知格式。
        check(old_end <= next_offset <= index, '载荷重叠或间隔越界，不能完整重建')
        gap = data[old_end:next_offset]
        if aligned and next_offset % 16 == 0:
            extra = len(gap) - (-old_end % 16)
            check(extra >= 0, '对齐间隔错误')
            length = extra + (-len(payload) % 16)
            if length != len(gap):
                check(not any(gap), '非零对齐填充长度改变，不能安全重建')
                gap = bytes(length)
        payload.extend(gap)

    for offset, size, name in physical:
        _, fields, raw = entries[name]
        flag, metadata = fields[3:]
        check(offset >= 32, '未知空文件偏移，不能完整重建：' + name)
        append_gap(cursor, offset)
        new_offset = len(payload)
        new = changes.get(name, raw)
        if new == raw:
            # 没改过的文件直接复制压缩流，避免因压缩器版本不同而改变原有数据。
            stored = data[offset:offset + size]
        elif flag == 1:
            c = zlib.compressobj(9, zlib.DEFLATED, -15)
            stored = c.compress(new) + c.flush()
        else:
            stored = new
        payload.extend(stored)
        fields_out[name] = (new_offset, len(stored), len(new), flag, metadata)
        cursor = offset + size
    append_gap(cursor, index)
    struct.pack_into('<I', payload, 8, len(payload))
    for name, (encoded, fields, raw) in entries.items():
        check(raw is not None or name not in changes, '不能替换特殊项')
        payload.extend(struct.pack('<I', len(encoded)) + encoded + struct.pack('<IIIHQ', *fields_out.get(name, fields)))
    payload.extend(data[end:])
    result = bytes(payload)
    verified, _, tail = parse_mix(result)
    # 重新解析成品，逐个核对名称、实际载荷、原标志及时间戳；特殊项的全部字段必须不变。
    check(list(verified) == list(entries) and result[tail:] == data[end:], '重建目录或尾部验证失败')
    for name, (_, fields, raw) in entries.items():
        _, new_fields, new_raw = verified[name]
        check(new_raw == changes.get(name, raw) and new_fields[3:] == fields[3:], '重建载荷或元数据验证失败：' + name)
        if raw is None:
            check(new_fields == fields, '特殊项目录记录改变：' + name)
    return result
