@echo off
chcp 65001 >nul
setlocal
REM 当前脚本位于 source\TalesTriggerMod，发行包根目录在上两级。  
set "ROOT=%~dp0.."
set "TMP=%ROOT%\.build\TalesTriggerMod"
if not exist "%TMP%" mkdir "%TMP%"
if not exist "%ROOT%\release" mkdir "%ROOT%\release"
REM 从环境变量寻找 MSVC 编译器，不绑定某台电脑的安装路径。  
where cl >nul 2>nul
if errorlevel 1 (
    echo [错误] 请在 MSVC x64 开发者命令提示符运行本脚本。  
    exit /b 1
)
REM 生成不依赖外部 C 运行库的 Windows x64 对象文件。  
cl /nologo /c /std:c++17 /O2 /GS- /EHsc- /GR- /utf-8 /W4 /WX /Fo"%TMP%\main.obj" "%~dp0src\main.cpp"
if errorlevel 1 exit /b 1
REM 链接包含全部必要系统版本 API 的独立 version.dll。  
link /nologo /DLL /NODEFAULTLIB /MACHINE:X64 /ENTRY:DllMain /IMPLIB:"%TMP%\version.lib" /OUT:"%ROOT%\release\version.dll" "%TMP%\main.obj" kernel32.lib
if errorlevel 1 exit /b 1
REM 发行目录仅保留一个 DLL，不复制测试缓存或配置文件。  
del /q "%ROOT%\release\TalesTriggerMod.ini" >nul 2>nul
REM 删除成功构建留下的临时产物。  
del /q "%TMP%\main.obj" "%TMP%\version.lib" "%TMP%\version.exp" >nul 2>nul
rd "%TMP%" >nul 2>nul
echo [完成] 已生成单文件 release\version.dll。  
exit /b 0
