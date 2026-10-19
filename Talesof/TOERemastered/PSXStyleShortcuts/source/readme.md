# TalesTriggerMod：构建、安装与游戏实机测试

当前 `release\version.dll` 是 **v0.5.3-test2 技能菜单图标定位修正测试 DLL**。LT→LB+B、RT→LB+A 四阶段原生事件已在 v0.5-test1 实机验收；v0.5.1-test1 的日志开关也已实机通过。当前版本只修改「术·技」技能设置页左侧最后两行的显示：尝试将 LB+B 改为单个 LT、LB+A 改为单个 RT；图标类型已通过实机验证；本版恢复原版横坐标，**位置仍需实机验收**。

## 安装与还原

关闭游戏，备份同目录旧 `version.dll`，将发行包内 `release\version.dll` 放到游戏 EXE 同目录。原有游戏文件不修改。测试失败时退出游戏移走 DLL 即可恢复。默认不创建、不修改日志文件；只有给游戏添加独立启动参数 `--log` 才会在 DLL 同目录追加 `TalesTriggerMod.log`。不使用 INI、map、在线资源或外部手柄接口。

## 事件顺序

LT：第 1 输入帧按住 LB；第 2 输入帧保持 LB 并按下 B；第 3 帧松开 B；第 4 帧松开 LB。

RT：第 1 输入帧按住 LB；第 2 输入帧保持 LB 并按下 A；第 3 帧松开 A；第 4 帧松开 LB。

从首帧到末帧相隔 3 个游戏输入帧。玩家真实 LB、A、B 的按住状态不被强制更改；两个扳机同时触发时将顺序执行，实体面键连续占用超过三个输入帧则丢弃请求，避免不合时宜的延迟触发。游戏自己的 Unity 回调提供 LT/RT，MOD 不读取物理手柄设备。

## 必须执行的实机测试

先在菜单、地图、剧情等战斗外场景分别单独按 LT/RT，确认没有新生成 LB+A/B。进入战斗后测试原版 LB+B、LB+A，再分别单独短按 LT/RT 两次；确认 LT=LB+B、RT=LB+A，并测试快速重复、真实 LB 长按和战斗中途退出。若战斗外出现额外动作，立即移走 DLL 并反馈日志。

日志 `[LT按下事件]`、`[LT开始时序]`、`[LT四阶段完成]` 及 RT 对应项目分别表示原版识别、序列启动和序列结束；**仅作诊断计数，不作为技能成功的唯一证据**。日志与实机现象一起反馈。技能设置页图标已替换，当前位置修正仍需实机检查。

## 从零构建

在 Visual Studio x64 开发者命令提示符运行同目录 `build.bat`。脚本从环境 PATH 获取 MSVC `cl`、Windows SDK `link`/`kernel32.lib`，不写死绝对路径；C++17、无运行时 CRT，输出根目录 `release\version.dll`，临时对象文件放在根目录 `.build\TalesTriggerMod` 后自动清理。

`src\input_sequence.hpp` 是实际 DLL 使用的四阶段状态机，`tools\test_input_sequence.cpp` 是不依赖游戏的 C++ 回归测试。在 MSVC 开发者命令提示符可以运行：

```bat
if not exist "..\..\.build\TalesTriggerMod" mkdir "..\..\.build\TalesTriggerMod"
cl /nologo /std:c++17 /EHsc /W4 /WX tools\test_input_sequence.cpp /Fe:"..\..\.build\TalesTriggerMod\test_input_sequence.exe"
"..\..\.build\TalesTriggerMod\test_input_sequence.exe"
```

## 静态验证

在 `source\TalesTriggerMod` 目录运行：

```text
python tools\validate_release.py ..\..\release\version.dll "游戏目录\GameNative.dll"
python tools\audit_native_inputs.py "游戏目录\GameNative.dll"
```

全量设计、ABI、已确认地址、失败方案与实机状态记录见 `docs\完整接档.md`，测试说明见 `docs\原生四阶段输入测试.md`。发行包独立包含所有源码、验证工具、既有逆向证据及当前 DLL，不依赖历史包。

## 日志开关

默认完全不写日志。只在游戏 EXE 启动命令行中增加独立的 `--log`，才会在 `version.dll` 所在目录追加 `TalesTriggerMod.log`。不传参数时，旧日志也不会被覆盖。

## 技能菜单图标

仅修改技能设置页面左侧最后两行，跳过原版 LB 图标绘制，再让 B/A 图标绘制接口使用游戏原生 LT/RT 类型。保留原版 `+0x2258BB` 的 `movaps xmm1, xmm13` 横坐标指令（44.5），避免图标跑到屏幕左侧。**不用 `--log` 也会修改 UI**，因为日志开关与功能开关彼此独立；仍然只有 `--log` 才写入日志。本版没有安装上一个只读调查版的六处通用图标追踪 Hook。

静态验证（游戏原始 DLL 路径需替换为实际文件）：

```text
python tools/validate_skill_menu_patch.py "游戏目录/GameNative.dll"
```

## 本次图标测试

替换 DLL 后直接启动，进入「术·技」技能设置页，查看左侧最后两行是否显示 LT、RT 单一图标，位置是否整齐；另检查前四行、切换角色、返回菜单、游戏中的 LT/RT 招式是否仍正常。不用再采集逐帧输入日志，出现显示不正确或游戏异常时恢复已验收的 v0.5.1-test1 DLL。详细指引见 `docs/技能菜单图标替换测试.md`。
