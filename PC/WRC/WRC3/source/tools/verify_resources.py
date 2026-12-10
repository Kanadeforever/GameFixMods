#!/usr/bin/env python3
"""从用户本地 DATA.MIX 验证 WRC3QOL 的片头与启动联网 BML 补丁。"""
from __future__ import annotations

import argparse
from pathlib import Path
import struct
import sys

import bml
import mix

INTRO = {
    "name": r"DATA\FSM\INITPHASE.BML",
    "size": 9968,
    "original_hash": 0xF0EF8E40,
    "patched_hash": 0x31B4F42F,
    "edits": [
        (0x036C, 12, "3000", "1"),
        (0x0638, 76, "INIT_PHASE_POST_LEGALS,MilestoneVideo", "INIT_PHASE_POST_LEGALS,PreIntro"),
        (0x0E34, 64, "INIT_PHASE_PRE_INTRO,IntroVideo", "INIT_PHASE_PRE_INTRO,Autosave"),
        (0x1268, 56, "EXIT_MOVIE,AutosaveWarning", "EXIT_MOVIE,Autosave"),
        (0x1330, 32, "AutosaveWarning", "Autosave"),
        (0x1538, 12, "7000", "1"),
    ],
}
ONLINE = {
    "name": r"DATA\FSM\MAINMENU.BML",
    "size": 30560,
    "original_hash": 0xA27F22B7,
    "patched_hash": 0xFE37A777,
    "edits": [
        (0x1300, 40, "CheckInviteRequest", "MainMenu"),
        (0x2BC0, 60, "PROCEED_MC,CheckInviteRequest", "PROCEED_MC,MainMenu"),
        (0x2C88, 56, "BACK_MC,CheckInviteRequest", "BACK_MC,MainMenu"),
        (0x2D4C, 64, "DISABLED_MC,CheckInviteRequest", "DISABLED_MC,MainMenu"),
        (0x2E18, 56, "EMPTY_MC,CheckInviteRequest", "EMPTY_MC,MainMenu"),
        (0x2EE8, 40, "CheckInviteRequest", "MainMenu"),
    ],
}


def fnv1a(data: bytes) -> int:
    """计算与 ASI 相同的 32 位 FNV-1a 指纹。"""
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
    return value


def patch_resource(raw: bytes, spec: dict) -> bytes:
    """按固定偏移修改 UTF-16LE 字符串，保留每个 BML 字段的原始容量。"""
    if len(raw) != spec["size"]:
        raise ValueError(f"{spec['name']} 长度不符：{len(raw)} / {spec['size']}")
    original_hash = fnv1a(raw)
    if original_hash != spec["original_hash"]:
        raise ValueError(f"{spec['name']} 原始指纹不符：0x{original_hash:08X}")

    result = bytearray(raw)
    for offset, capacity, old, new in spec["edits"]:
        if offset < 4 or offset + capacity > len(result):
            raise ValueError(f"{spec['name']} 补丁偏移越界：0x{offset:X}")
        stored_capacity, = struct.unpack_from("<I", result, offset - 4)
        if stored_capacity != capacity:
            raise ValueError(f"{spec['name']} 字符串容量不符：0x{offset:X}")
        old_bytes = old.encode("utf-16le") + b"\0\0"
        new_bytes = new.encode("utf-16le") + b"\0\0"
        if len(new_bytes) > len(old_bytes) or len(old_bytes) > capacity:
            raise ValueError(f"{spec['name']} 字符串替换长度不安全：{old!r}")
        if result[offset:offset + len(old_bytes)] != old_bytes:
            raise ValueError(f"{spec['name']} 原始字符串不符：0x{offset:X}")
        if any(result[offset + len(old_bytes):offset + capacity]):
            raise ValueError(f"{spec['name']} 原始字符串填充区不是全零：0x{offset:X}")
        result[offset:offset + capacity] = new_bytes + bytes(capacity - len(new_bytes))

    patched = bytes(result)
    patched_hash = fnv1a(patched)
    if patched_hash != spec["patched_hash"]:
        raise ValueError(f"{spec['name']} 补丁结果指纹错误：0x{patched_hash:08X}")
    return patched


def find_fsm(root: bml.Node, name: str) -> bml.Node:
    """从 BML 根节点中定位唯一指定名称的 FSM。"""
    found = [node for node in root.children
             if node.name == "FSM" and dict(node.attrs).get("Name") == name]
    if len(found) != 1:
        raise ValueError(f"FSM {name!r} 数量不为 1")
    return found[0]


def find_state(fsm: bml.Node, name: str) -> bml.Node:
    """定位唯一状态，供状态路径验证使用。"""
    found = [node for node in fsm.children
             if node.name == "State" and dict(node.attrs).get("Name") == name]
    if len(found) != 1:
        raise ValueError(f"状态 {name!r} 数量不为 1")
    return found[0]


def property_values(node: bml.Node, property_name: str) -> list[str]:
    """读取指定状态中同名属性的所有值，保留原始属性顺序。"""
    return [dict(child.attrs).get("Value", "") for child in node.children
            if child.name == "Property" and dict(child.attrs).get("Name") == property_name]


def verify_intro(raw: bytes) -> bytes:
    """验证片头视频不可达，同时确认必要初始化和加载状态仍在路径中。"""
    patched = patch_resource(raw, INTRO)
    root = bml.decode(patched)
    fsm = find_fsm(root, "InitFlow")
    states = {dict(node.attrs)["Name"]: node for node in fsm.children if node.name == "State"}
    expected_path = [
        "PreLegals", "Legals", "PostLegals", "PreIntro", "Autosave",
        "PostIntroLoadingOpen", "PostIntro", "PostIntroLoadingClose",
    ]
    path = []
    current = "PreLegals"
    while current != "EXIT_PROCEED":
        if current in path or current not in states:
            raise ValueError(f"片头状态路径异常：{current}")
        path.append(current)
        transitions = property_values(states[current], "Transition")
        if len(transitions) != 1:
            raise ValueError(f"状态 {current} 的 Transition 数量异常：{transitions}")
        parts = transitions[0].split(",")
        current = parts[-1]
    if path != expected_path:
        raise ValueError(f"片头状态路径不符合预期：{path}")
    if property_values(states["Legals"], "AutoSkipTimeMillis") != ["1"]:
        raise ValueError("版权页自动跳过时间不是 1ms")
    if property_values(states["Autosave"], "AutoSkipTimeMillis") != ["1"]:
        raise ValueError("自动存档提示自动跳过时间不是 1ms")
    if "MilestoneVideo" in path or "DBoxVideo" in path or "IntroVideo" in path:
        raise ValueError("启动视频仍在正常启动路径中")
    return patched


def verify_online(raw: bytes) -> bytes:
    """验证启动时自动邀请检查被绕过，手动在线入口和邀请标签仍保留。"""
    patched = patch_resource(raw, ONLINE)
    root = bml.decode(patched)
    fsm = find_fsm(root, "MainMenu")
    labels = {dict(node.attrs).get("Name"): dict(node.attrs).get("StateName")
              for node in fsm.children if node.name == "Label"}
    if labels.get("GoToMainMenu") != "MainMenu":
        raise ValueError("GoToMainMenu 未直接进入本地主菜单")
    if labels.get("GoToNotFirstTime") != "MainMenu":
        raise ValueError("GoToNotFirstTime 未直接进入本地主菜单")
    if labels.get("GoToCheckInvite") != "CheckInviteRequest":
        raise ValueError("显式邀请检查入口被意外修改")
    first_save = find_state(fsm, "GameProgressionFirstSave")
    expected = [
        "PROCEED_MC,MainMenu", "BACK_MC,MainMenu",
        "DISABLED_MC,MainMenu", "EMPTY_MC,MainMenu",
    ]
    if property_values(first_save, "Transition") != expected:
        raise ValueError("首次存档后的自动邀请检查路径未全部绕过")
    main_menu = find_state(fsm, "MainMenu")
    if "ONLINE,GotoOnline" not in property_values(main_menu, "Transition"):
        raise ValueError("手动在线入口被意外删除")
    find_state(fsm, "CheckInviteRequest")
    return patched


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("data_mix", type=Path, help="原版 DATA.MIX")
    parser.add_argument("--extract-dir", type=Path, help="可选：导出补丁前后的目标 BML 供人工检查")
    args = parser.parse_args()

    entries, _, _ = mix.parse_mix(args.data_mix.read_bytes())
    for spec, verify in ((INTRO, verify_intro), (ONLINE, verify_online)):
        if spec["name"] not in entries:
            raise ValueError(f"MIX 缺少资源：{spec['name']}")
        raw = entries[spec["name"]][2]
        if raw is None:
            raise ValueError(f"资源没有可读取载荷：{spec['name']}")
        patched = verify(raw)
        print(f"[通过] {spec['name']}：{len(raw)} 字节；原始及补丁指纹、BML 结构和状态路径均匹配。")
        if args.extract_dir:
            args.extract_dir.mkdir(parents=True, exist_ok=True)
            stem = Path(spec["name"].split("\\")[-1]).stem
            (args.extract_dir / f"{stem}.original.bml").write_bytes(raw)
            (args.extract_dir / f"{stem}.patched.bml").write_bytes(patched)
            (args.extract_dir / f"{stem}.patched.xml").write_bytes(bml.export_bml(patched))
    print("[完成] WRC3QOL 的 SkipIntro 和 SkipOnline 资源补丁验证通过。")


if __name__ == "__main__":
    main()
