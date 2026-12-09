# 构建说明

项目只支持游戏实际使用的 Windows x86 架构。发行目录已有可直接安装的 Clang/LLD x86 产物。

- MSVC：打开 x86 Native Tools Command Prompt，运行 `build.bat`。需要 Visual Studio 的 C++ 工具及 Windows SDK。
- MinGW-w64：将 x86 工具链放入 PATH，运行 `build.bat mingw`。默认使用 `i686-w64-mingw32-gcc`，也可通过 `CC` 环境变量指定编译器名称或路径。
- Linux 交叉构建：安装 Clang、LLD、Python 3，运行 `python3 tools/build_cross.py`。不依赖 Windows SDK，工具将核对并修正手工生成的系统导入库所产生的 stdcall 导入名。输出为标准 PE32 DLL。

构建输出为根目录 `release/WRC4QOL.asi` 和同名 INI。Windows 构建成功后自动清理中间目录，失败保留中间文件。交叉构建中间文件存放于 `.build`。不需要游戏文件参与构建。

云端已经实际完成 Clang/LLD 交叉构建。MSVC 和 MinGW-w64 的 Windows 构建入口已提供，但当前环境未能执行这两个工具链。用户已验收启动器与片头修复；此前联网未通过，当前主菜单状态机修改待实机验收。

## 历史联网配置研究工具的独立验证

在有 Python 3 和 GCC 的环境运行 `python tools/verify_netconfig.py <原始DATA.MIX>`，也可在命令行追加多个 MIX 样本。可使用 `--cc` 指定本机 C 编译器，要求能生成并运行普通 C99 可执行文件。工具在系统临时目录编译 `tools/test_netconfig.c`，只读取提供的 MIX，独立按 BML 节点计算期望数据，并对历史独立研究代码进行回归测试（不参与当前 ASI 构建）。测试不会改动任何输入资源，不需要先前的工具包。


## 片头配置补丁的独立验证

运行 `python tools/verify_intro.py <原始DATA.MIX> [其他DATA.MIX]`。需要 Python 3.10+ 及可运行的本机 C 编译器（默认 GCC，可用 `--cc` 指定）。工具直接从 MIX 读取 BML，并使用同目录独立的 BML 解析器重编码期望状态机，再测试实际发行源码的 C 差分函数和拒绝条件。不依赖此前版本或其他项目文件。

## 主菜单自动联网补丁的独立验证

运行 `python tools/verify_online.py <原始DATA.MIX> [其他DATA.MIX]`。要求同片头验证工具，独立重编码五处入口并验证实际 C 差分函数。
