# WRC3QOL 逆向验证工具说明

本目录包含构建辅助和静态验证工具，不参与游戏运行时加载。

## 1. 验证 EXE 与启动器版本

```bat
py source\tools\verify_binary.py "游戏目录\WRC3.exe" "游戏目录\LauncherDialogDLL.dll"
```

工具会检查 PE32 架构、映像大小、DATA.MIX 修改标志回调、BML 构建函数及调用点、分辨率过滤和启动器 DPI 导出入口。

## 2. 验证 DATA.MIX 中的状态机资源

```bat
py source\tools\verify_resources.py "游戏目录\DATA.MIX"
```

可选导出原始和补丁后的 BML/XML：

```bat
py source\tools\verify_resources.py "游戏目录\DATA.MIX" --extract-dir .build\BML验证
```

该工具只读取 DATA.MIX，不会改写或重封包游戏资源。

## 3. 独立测试 C 补丁表

在有 GCC 的主机上运行：

```bat
gcc -std=c11 -O2 -Wall -Wextra -Werror source\tools\test_bml_patch.c -o .build\test_bml_patch.exe
.build\test_bml_patch.exe .build\BML验证\INITPHASE.original.bml intro
.build\test_bml_patch.exe .build\BML验证\MAINMENU.original.bml online
```

测试程序使用与 ASI 相同的偏移、字符串容量、UTF-16LE 填充及 FNV-1a 指纹规则。它只验证补丁表，不会启动游戏或修改原始 DATA.MIX。

## 4. MIX/BML 解析模块

- `mix.py`：解析 Milestone MIX v1 目录、XOR 文件名和 Raw DEFLATE 载荷。
- `bml.py`：解析及验证 Milestone BML 节点结构，并导出可读 XML。

这些脚本用于验证用户本地资源；发行版不包含游戏 DATA.MIX 或 MENU.MIX。
