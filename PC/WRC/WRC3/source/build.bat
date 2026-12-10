@echo off
chcp 65001 >nul
setlocal
REM 在脚本目录定位统一构建目录和发行目录。  
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\.build\WRC3QOL"
set "RELEASE=%ROOT%\release"
if not exist "%BUILD%" mkdir "%BUILD%"
if not exist "%RELEASE%" mkdir "%RELEASE%"
if /i "%~1"=="mingw" goto mingw
REM MSVC 使用 x86 开发者命令提示符，避免硬编码安装路径。  
where cl >nul 2>nul || goto no_msvc
if /i not "%VSCMD_ARG_TGT_ARCH%"=="x86" goto no_msvc
cl /nologo /LD /O2 /MT /utf-8 /W4 /Fo"%BUILD%\main.obj" "%~dp0src\main.c" /link /MACHINE:X86 /OUT:"%BUILD%\WRC3QOL.asi" /IMPLIB:"%BUILD%\WRC3QOL.lib" kernel32.lib
if errorlevel 1 goto fail
copy /y "%BUILD%\WRC3QOL.asi" "%RELEASE%\WRC3QOL.asi" >nul || goto fail
copy /y "%~dp0config\WRC3QOL.ini" "%RELEASE%\WRC3QOL.ini" >nul || goto fail
rmdir /s /q "%BUILD%"
echo [完成] x86 ASI 已生成。  
exit /b 0
:mingw
REM 允许使用环境变量 CC 指定任意可用的 x86 MinGW-w64 编译器。  
if not defined CC set "CC=i686-w64-mingw32-gcc"
where "%CC%" >nul 2>nul || goto fail
"%CC%" -m32 -shared -O2 -Wall -finput-charset=UTF-8 -fexec-charset=UTF-8 -o "%BUILD%\WRC3QOL.asi" "%~dp0src\main.c" -lkernel32
if errorlevel 1 goto fail
copy /y "%BUILD%\WRC3QOL.asi" "%RELEASE%\WRC3QOL.asi" >nul || goto fail
copy /y "%~dp0config\WRC3QOL.ini" "%RELEASE%\WRC3QOL.ini" >nul || goto fail
rmdir /s /q "%BUILD%"
echo [完成] x86 ASI 已生成。  
exit /b 0
:no_msvc
echo [错误] 请打开 MSVC x86 开发者命令提示符，或者使用 build.bat mingw。  
exit /b 1
:fail
echo [错误] 构建失败，保留临时目录供诊断。  
exit /b 1
