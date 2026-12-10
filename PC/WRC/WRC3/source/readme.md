# WRC3QOL 构建说明

## 构建目标

- 目标平台：Windows x86。
- 输出文件：`release/WRC3QOL.asi`、`release/WRC3QOL.ini`。
- 临时文件：`.build/WRC3QOL/`。
- 代码不依赖第三方运行库；ASI 仅导入 KERNEL32。
- DLL 黑名单实现位于 `source/src/moduleblock.h`，由主编译单元直接包含。
- 新增 `GetPrivateProfileSectionW` 用于读取任意 DLL 文件名配置；直接入口 Hook 使用 `VirtualAlloc` 分配 trampoline；发行 ASI 共导入 16 个 KERNEL32 API。

## MSVC x86 构建

打开 MSVC x86 Native Tools Command Prompt，在项目根目录运行：

```bat
source\build.bat
```

## MinGW-w64 x86 构建

确保 `i686-w64-mingw32-gcc` 位于 PATH，然后运行：

```bat
source\build.bat mingw
```

也可以通过 `CC` 环境变量指定其他可用的 x86 MinGW-w64 编译器。

## Clang/LLD 交叉构建

需要 `clang` 和 `lld-link` 位于 PATH：

```bat
py source\tools\build_cross.py
```

构建脚本自动创建 `.build` 和 `release`，成功后只清理本任务生成的临时文件。

## 静态验证

验证 EXE 和启动器签名：

```bat
py source\tools\verify_binary.py "游戏目录\WRC3.exe" "游戏目录\LauncherDialogDLL.dll"
```

验证原版 DATA.MIX 中的片头和主菜单 BML 资源：

```bat
py source\tools\verify_resources.py "游戏目录\DATA.MIX"
```

在具有 GCC 的主机上，可将 BML 资源从 DATA.MIX 提取后运行 `source/tools/test_bml_patch.c`，验证 C 补丁表与预期资源指纹一致。工具的详细说明见 `source/tools/使用说明.md`。

## DLL 黑名单解析单元测试

在具备 GCC 的主机上运行：

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -fshort-wchar source/tools/test_moduleblock.c -o test_moduleblock
./test_moduleblock
```

该测试使用模拟的 Win32 API，检查文件名校验、布尔值解析、大小写无关匹配、重复项覆盖、x86 指令解码、ENDBR32 保留、VEX 拒绝、trampoline 生成、相对分支拒绝及加载回调；不需要启动游戏。
