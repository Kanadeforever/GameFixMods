# JuicedDisplayFix v0.4-test2

32 位 ASI。修复多屏主屏选择、Config 每次打开恢复设置，以及窗口化与全屏分辨率列表不一致的问题。本版改用特征码定位并按 Ultimate ASI Loader 的 InitializeASI 约定初始化。

## 安装

退出游戏和 Config，将 `JuicedDisplayFix.asi` 替换到 UAL 扫描目录（例如游戏的 scripts 目录），删除其他目录的旧同名插件，避免同时加载。

本项目以 **Ultimate ASI Loader x86 的 d3d9.dll 代理**作为游戏和 Config 的共同入口，保留 UAL 默认 `DontLoadFromDllMain=1`。显示修复不需要 JuicedWidescreenFix；按自己的需求单独安装宽屏/FOV 补丁。旧宽屏补丁若在 Config 中崩溃是独立问题，本插件不负责屏蔽它。

不要把本 ASI 改名成 d3d9.dll。本包不附带或修改 UAL，不改用户 Loader 配置，也不修改原始游戏 EXE、DAT。

## 特征码兼容范围

不再以 EXE 名称、时间戳、SizeOfImage、基址或固定 RVA 判断版本。关键挂钩和数据地址由运行时特征及关联指令解析，因此可以适应保持关键逻辑的地址布局变化。

官方 1.01 磁盘代码仍受保护。若 ASI 加载时关键代码尚未就绪，插件保留等待状态，并在 Direct3DCreate9 调用前同步重试；不修改或绕过游戏原有的光盘/保护检查。正版游戏仍需满足其正常启动条件。

特征码不是所有 MOD/免 CD EXE 的通用保证：若其他修改改变了关键指令、ABI 或造成多处歧义，插件会保留原逻辑。不能把未知 EXE 的加载成功等同全部功能验收通过。

## 日志

默认直接运行 EXE 不创建或写入日志。需要时使用：

```bat
Juiced.exe --log
JuicedConfig.exe --log
```

启用后，在 ASI 目录生成 `JuicedDisplayFix-实际EXE文件名.log`，清空对应旧日志后记录本次运行；游戏和 Config 互不清空。默认启动不删除已有旧日志。

日志解释：

- `SESSION v0.4-test2`：当前版本初始化。
- `PATTERNS game/config ...`：已解出完整定位结果。
- `INSTALLED game/config ...`：修复已安装。
- `PATTERNS_PENDING ...`：关键代码未就绪或尚不能完整定位，此时还没有改写游戏挂钩。
- `DEFER_FAILED ...`：未能建立延迟安装边界。

## 行为与回退

Config 适配器锁定 Windows 主屏，分辨率列表在全屏/窗口化下相同。窗口化状态、保存方式、实际 D3D9 全屏/窗口模式不变；超出桌面的窗口尺寸可能超出可见区域。

本插件不修改宽屏/FOV 常量；可在没有宽屏插件时独立工作。不能用特征码修复其他 ASI 在 Config 中的无效地址写入。

卸载：退出两个程序后移除 ASI。不要在进程运行时动态卸载。
