# WRC3QOL v0.1-test5

WRC 3（WRC 3 FIA World Rally Championship）的 x86 ASI 质量改进插件。

## 当前功能

- 解除启动器 1920×1200 最大分辨率限制及宽高比过滤，保留系统原生显示模式和 640×480 最低限制。
- 修复启动器高 DPI 显示问题，只在启动器调用期间临时切换线程 DPI 上下文。
- 屏蔽汉化导致的 `DATA.MIX` 专用修改提示，不关闭其他文件检查。
- 跳过启动时的 Milestone、DBox、Intro 三段视频；保留必要初始化、加载流程和主菜单。
- 跳过启动时自动邀请检查；保留本地菜单和手动在线入口。
- 同名 INI、日志开关及每次启动清理旧日志。
- 通用 DLL 加载黑名单：直接拦截 ntdll!LdrLoadDll 函数入口，按 DLL 文件名和布尔值控制可选第三方模块，未列出的 DLL 保持原样。

## 安装

将 `release/WRC3QOL.asi` 和 `release/WRC3QOL.ini` 放到 `WRC3.exe` 同目录，并使用 32 位 ASI Loader。

## 说明

当前补丁针对已分析的 WRC3 V1.0 SKIDROW NODVD 二进制版本。未知版本会因签名不匹配而拒绝修改。所有游戏补丁只作用于进程内存，不改写 EXE、DLL 或 MIX 文件。

DLL 黑名单通过 x86 trampoline 接管 ntdll!LdrLoadDll 入口，覆盖经系统原生加载器进行的常规 DLL 加载；已经加载的模块不会被强制卸载。若系统函数入口无法安全解码，插件会记录入口字节并放弃安装。详细说明见 `docs/使用说明.md`；独立构建说明见 `source/readme.md`；完整技术接档见 `docs/完整接档.md`。
