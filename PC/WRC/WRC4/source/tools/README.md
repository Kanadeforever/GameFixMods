# 工具说明

工具均只读用户提供的 MIX，验证不需要旧发行包。需要 Python 3.10+ 及本机 GCC 或可运行 C99 可执行文件的编译器（通过 --cc 选择）。

- `verify_online.py DATA.MIX`：解析主菜单 BML，独立生成期望的五处自动登录入口修改，编译 test_online.c 验证正式差分函数。
- `verify_intro.py DATA.MIX`：同样验证启动状态机的片头补丁。
- `verify_netconfig.py DATA.MIX`：独立验证历史四项底层参数研究函数，仅用于分析，不参与 ASI 构建。
- 各验证脚本可追加多个 MIX 路径，临时 C 程序存于系统临时目录，退出自动删除。
- `bml.py` 为上述工具共用的 BML 解码和编码模块。
- `build_cross.py` 使用 Linux 上的 Clang/LLD 构建 Windows x86 ASI，检查 PE 系统导入表，不依赖 Windows SDK；输出至 release，清理本工具的临时文件。详见上一级 readme.md。
