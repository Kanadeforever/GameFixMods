// 为启动开关建立纯函数回归测试，避免日志开关误匹配安装路径和相近参数。
#include "../src/log_switch.hpp"
#include <cassert>

int main(){
    using native_log::hasLogSwitch;
    assert(!hasLogSwitch(nullptr));
    assert(!hasLogSwitch(L"game.exe"));
    assert(!hasLogSwitch(L"\"C:\\Game Folder\\Tales.exe\""));
    assert(!hasLogSwitch(L"\"C:\\--log\\Tales.exe\""));
    assert(!hasLogSwitch(L"game.exe --logging"));
    assert(!hasLogSwitch(L"game.exe --log=1"));
    assert(!hasLogSwitch(L"game.exe XX--log"));
    assert(!hasLogSwitch(L"game.exe \"--log disabled\""));
    assert(hasLogSwitch(L"game.exe --log"));
    assert(hasLogSwitch(L"\"C:\\Game Folder\\Tales.exe\" --log"));
    assert(hasLogSwitch(L"game.exe -fullscreen --log -width 1920"));
    assert(hasLogSwitch(L"game.exe \"--log\""));
    assert(hasLogSwitch(L"game.exe --log  "));
    return 0;
}
