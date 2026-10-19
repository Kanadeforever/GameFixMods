# TalesTriggerMod 自制验证工具使用说明

本目录所有工具仅供项目源码构建前后验证使用。它们不会写入或修改用户的游戏文件，也不会联网下载资料。游戏安装目录中的 `GameNative.dll` 是逆向校验输入，不需要复制到本项目发行包。

## 原生事件状态机测试

`test_input_sequence.cpp` 直接包含 `../src/input_sequence.hpp`，即正式 DLL 实际使用的四阶段输入序列。它验证 LT→LB+B、RT→LB+A、四次原生输入更新的边沿顺序、实体 LB 保持、角色战斗退出时的清理、两个扳机同时按下的排队、实体面键冲突和超期请求丢弃。可以在已安装 C++17 编译器的环境独立编译运行，无须游戏和 Windows 系统 API。

在 Windows 的 Visual Studio x64 开发者命令提示符中，进入 `source\TalesTriggerMod`，执行：

```bat
if not exist "..\..\.build\TalesTriggerMod" mkdir "..\..\.build\TalesTriggerMod"
cl /nologo /std:c++17 /EHsc /W4 /WX tools\test_input_sequence.cpp /Fe:"..\..\.build\TalesTriggerMod\test_input_sequence.exe"
"..\..\.build\TalesTriggerMod\test_input_sequence.exe"
```

测试程序只操作自己分配的模拟游戏输入记录，不会控制真实手柄。测试通过表示状态机数据正确，**不等于游戏战斗技能已经实机验收**。

## 原生游戏文件与已编译 DLL 检查

`validate_release.py` 使用 Python 标准库验证目标游戏的 PE 标识、SHA-256、原生输入回调机器码、生成 DLL 的 Windows x64 架构、十项系统 Version API 导出和导入依赖。进入 `source\TalesTriggerMod` 执行：

```text
python tools\validate_release.py ..\..\release\version.dll "游戏目录\GameNative.dll"
```

`audit_native_inputs.py` 会核查 A、B、LB、LT、RT 五个游戏原生逻辑操作的输入偏移和位掩码，还可以打印通用输入消费者的直接调用候选：

```text
python tools\audit_native_inputs.py "游戏目录\GameNative.dll"
```

## 历史逆向审计工具

`trace_battle_chain.py`、`validate_native_branches.py`、`validate_control_commit.py`、`validate_action_edge.py` 用于只读复核不同历史阶段发现的调用关系和动作边沿。它们不代表当前 v0.5-test1 的 Hook。不要根据旧工具的“指令匹配成功”判断本版技能已经出招。

这些工具的源文件顶部说明了参数和校验对象。各阶段的地址、成功与失败结论，见发行包 `docs\完整接档.md`。

## 技能菜单图标调用核验

`audit_icon_calls.py` 使用 Python 标准库，从原版 `GameNative.dll` 的六条 CALL 机器码推导真实目标地址，确认都为 `+0x13D70` 图标号转换器，并同时核对 LB、LT、RT 的图标编号：

```text
python tools\audit_icon_calls.py "游戏目录\Tales of Eternia Remastered_Data\Plugins\x86_64\GameNative.dll"
```

该脚本不能确定哪个调用位置属于技能设置菜单；只有开启 `--log` 收集实机 UI 调用才能确认。详细操作见 `docs\技能图标调用追踪.md`。

## 技能菜单图标局部修改的只读验证

使用 `python tools\validate_skill_menu_patch.py "游戏目录\GameNative.dll"`，核对技能菜单最后两行绘制的两处替换指令及保留的原版 44.5 横坐标。此脚本只读，不修改原始 DLL；实机图像仍需另行验收。
