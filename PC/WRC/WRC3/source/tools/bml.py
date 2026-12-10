"""Milestone BML 与 XML 双向转换，采用原版节点布局。"""
import struct
import re
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field

NS = 'urn:milestone-bml:1'
TEXT = '{' + NS + '}text'
ELEMENT = '{' + NS + '}element'
NAME = '{' + NS + '}name'
ET.register_namespace('bml', NS)


def check(ok, message):
    # 遇到未知格式时停止，避免悄悄丢弃游戏数据。
    if not ok:
        raise ValueError(message)


@dataclass
class Node:
    # 元素和文字节点在 BML 中分别拥有自己的头部；属性保持原始顺序。
    name: str
    attrs: list = field(default_factory=list)
    children: list = field(default_factory=list)
    value: str | None = None


def read_string(data, pos, limit):
    # 长度包含 UTF-16LE 终止符及四字节对齐填充，而不包含长度字段本身。
    check(pos + 4 <= limit, '字符串长度越界')
    size, = struct.unpack_from('<I', data, pos)
    end = pos + 4 + size
    check(size >= 4 and size % 4 == 0 and end <= limit, '字符串长度非法')
    raw = data[pos + 4:end]
    text = raw.decode('utf-16le').rstrip('\0')
    check('\0' not in text, '字符串存在内部 NUL')
    # 部分第三方编辑器省略终止符或保留多余填充；读取其有效文字，写出时统一恢复原版规范。
    return text, end


def string_bytes(text):
    # 根据修改后的文字重新计算字节数，允许值变长、变短和中文字符。
    check('\0' not in text, '字符串不可包含 NUL')
    raw = (text + '\0').encode('utf-16le')
    raw += b'\0' * (-len(raw) % 4)
    return struct.pack('<I', len(raw)) + raw


def decode(data):
    # 文件头为版本、根节点偏移和全部节点数量。每个节点均有 36 字节头。
    check(len(data) >= 48, 'BML 太短')
    version, root, expected = struct.unpack_from('<III', data)
    check((version, root) == (0, 12), '不支持的 BML 文件头')
    count = 0

    def read_node(pos, limit):
        nonlocal count
        check(pos + 36 <= limit, '节点头越界')
        zero, header, size, kind, vo, ac, ao, cc, co = struct.unpack_from('<9I', data, pos)
        end = pos + size
        check(zero == 0 and header == 36 and kind in (1, 3) and pos + 36 <= end <= limit, f'未知节点格式：0x{pos:X}')
        count += 1
        name, q = read_string(data, pos + header, end)
        attrs, children, value = [], [], None
        # 属性记录依次包含记录大小、保留字段、名称与值。
        check((q == pos + ao) if ac else (ao in (0, q-pos, size)), '属性偏移错误')
        for _ in range(ac):
            check(q + 8 <= end, '属性头越界')
            length, reserved = struct.unpack_from('<II', data, q)
            ae = q + length
            check(reserved == 0 and q + 8 <= ae <= end, '属性记录非法')
            key, r = read_string(data, q + 8, ae)
            val, r = read_string(data, r, ae)
            check(r == ae and key not in dict(attrs), '属性长度错误或名称重复')
            attrs.append((key, val))
            q = ae
        if vo:
            check(q == pos + vo, '文字偏移错误')
            value, q = read_string(data, q, end)
        # 子节点紧跟在本节点的名称、属性及文字之后，各自使用相对偏移。
        check((q == pos + co) if cc else (co in (0, q-pos)), '子节点偏移错误')
        for _ in range(cc):
            child, q = read_node(q, end)
            children.append(child)
        check(q == end, '节点存在未解释字节')
        check((kind == 1 and value is None) or (kind == 3 and name == 'text' and value is not None and not attrs and not children), '未知文字节点结构')
        return Node(name, attrs, children, value), end

    node, end = read_node(root, len(data))
    check(end == len(data) and count == expected and node.value is None, '根节点长度或节点数量不一致')
    return node


def encode(root):
    # 由树结构自底向上计算子树总长度、属性偏移与文字偏移。
    count = 0

    def write_node(node):
        nonlocal count
        count += 1
        name = string_bytes(node.name)
        attrs = bytearray()
        for key, value in node.attrs:
            pair = string_bytes(key) + string_bytes(value)
            attrs += struct.pack('<II', len(pair) + 8, 0) + pair
        text = string_bytes(node.value) if node.value is not None else b''
        children = b''.join(write_node(c) for c in node.children)
        ao = 36 + len(name)
        vo = ao + len(attrs)
        co = vo + len(text)
        return struct.pack('<9I', 0, 36, co + len(children), 3 if text else 1,
                           vo if text else 0, len(node.attrs), ao if attrs else 0,
                           len(node.children), co if children else 0) + name + attrs + text + children

    body = write_node(root)
    return struct.pack('<III', 0, 12, count) + body


def to_xml(root):
    # 普通单值节点显示为标准 XML 文字；复杂混合内容使用专用文字元素，避免格式化空白混入数据。
    def element(node, depth=0):
        # 部分相机类名以冒号开头，不符合标准 XML 名称语法，使用显式名称属性保存。
        e = ET.Element(node.name if re.fullmatch(r'[A-Za-z_][A-Za-z0-9_.-]*', node.name) else ELEMENT, dict(node.attrs))
        if e.tag == ELEMENT:
            e.set(NAME, node.name)
        if len(node.children) == 1 and node.children[0].value not in (None, ''):
            e.text = node.children[0].value
        else:
            for child in node.children:
                if child.value is not None:
                    t = ET.SubElement(e, TEXT)
                    t.text = child.value
                else:
                    e.append(element(child, depth + 1))
            if len(e):
                e.text = '\n' + '  ' * (depth + 1)
                for i, ch in enumerate(e):
                    ch.tail = '\n' + '  ' * (depth + (i != len(e) - 1))
        return e
    # XML 解析会规范化原始 CR，因此使用字符引用保存回车及属性中的控制空白。
    result = ET.tostring(element(root), encoding='utf-8', xml_declaration=True).replace(b'\r', b'&#13;') + b'\n'
    return result


def from_xml(data):
    # 禁止 DTD，避免实体扩张；标准 XML 元素及属性直接映射到 BML。
    check(b'<!DOCTYPE' not in data.upper() and b'<!ENTITY' not in data.upper(), '不支持 DTD 或实体声明')
    root = ET.fromstring(data)

    def convert(e):
        check(isinstance(e.tag, str) and (e.tag == ELEMENT or not e.tag.startswith('{')), '不支持普通 XML 命名空间')
        attrs = dict(e.attrib)
        name = attrs.pop(NAME, None) if e.tag == ELEMENT else e.tag
        check(bool(name) and all(not k.startswith('{') for k in attrs), '元素名称或属性非法')
        n = Node(name, list(attrs.items()))
        if not len(e):
            if e.text is not None:
                n.children.append(Node('text', value=e.text))
        else:
            if e.text and e.text.strip():
                n.children.append(Node('text', value=e.text))
            for ch in e:
                if ch.tag == TEXT:
                    check(not ch.attrib and not len(ch), 'bml:text 只允许文字')
                    n.children.append(Node('text', value=ch.text or ''))
                else:
                    n.children.append(convert(ch))
                if ch.tail and ch.tail.strip():
                    n.children.append(Node('text', value=ch.tail))
        return n
    return convert(root)


def export_bml(data):
    # 每次导出后立即验证 XML 能否恢复同一棵树；不支持的内容绝不输出伪无损文件。
    node = decode(data)
    xml = to_xml(node)
    check(from_xml(xml) == node, 'XML 往返改变了节点内容')
    return xml
