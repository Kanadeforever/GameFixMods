// 纯 GameNative 原生输入事件层 MOD。只有当游戏自己的 LT/RT 报告按下，才提交四阶段组合。
// 顺序固定为 LB 按住 → A/B 按下 → A/B 松开 → LB 松开；每一步占一个原生输入帧。
// 系统 Version API 仅用于透明代理和日志，不读取手柄设备、模拟轴或系统键盘。
#include "input_sequence.hpp"
#include "log_switch.hpp"
extern "C" void* _InterlockedCompareExchangePointer(void* volatile*, void*, void*);
#pragma intrinsic(_InterlockedCompareExchangePointer)

typedef unsigned char U8;
typedef unsigned int U32;
typedef unsigned long long U64;
typedef long long I64;
typedef int I32;
typedef int BOOL;
typedef void* HANDLE;
typedef void* HMODULE;
typedef void* FARPROC;
typedef const wchar_t* LPCWSTR;
typedef const char* LPCSTR;
#define FILE_APPEND_DATA 0x00000004u
#define OPEN_ALWAYS 4u
#define FILE_SHARE_WRITE 2u
#define WINAPI __stdcall
#define EXPORT extern "C" __declspec(dllexport)
#define IMPORT extern "C" __declspec(dllimport)
#define INVALID_HANDLE_VALUE ((HANDLE)(I64)-1)
#define DLL_PROCESS_ATTACH 1u
#define GENERIC_WRITE 0x40000000u
#define FILE_SHARE_READ 1u
#define FILE_ATTRIBUTE_NORMAL 0x80u

IMPORT HMODULE WINAPI GetModuleHandleW(LPCWSTR);
IMPORT U32 WINAPI GetModuleFileNameW(HMODULE,wchar_t*,U32);
IMPORT const wchar_t* WINAPI GetCommandLineW();
IMPORT U32 WINAPI GetCurrentProcessId();
IMPORT U32 WINAPI GetSystemDirectoryW(wchar_t*,U32);
IMPORT HMODULE WINAPI LoadLibraryW(LPCWSTR);
IMPORT FARPROC WINAPI GetProcAddress(HMODULE,LPCSTR);
IMPORT HANDLE WINAPI CreateThread(void*,U64,U32(WINAPI*)(void*),void*,U32,U32*);
IMPORT void WINAPI Sleep(U32);
IMPORT BOOL WINAPI DisableThreadLibraryCalls(HMODULE);
IMPORT HANDLE WINAPI CreateFileW(LPCWSTR,U32,U32,void*,U32,U32,HANDLE);
IMPORT BOOL WINAPI WriteFile(HANDLE,const void*,U32,U32*,void*);
IMPORT BOOL WINAPI CloseHandle(HANDLE);
// 局部 UI 修改使用系统内存页面保护 API，不加载外部图形模块。
IMPORT BOOL WINAPI VirtualProtect(void*,U64,U32,U32*);
IMPORT BOOL WINAPI FlushInstructionCache(HANDLE,const void*,U64);
IMPORT HANDLE WINAPI GetCurrentProcess();
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_EXECUTE_READ 0x20u


static const U32 IMAGE_STAMP=0x6AA025F0u;
static const U32 IMAGE_SIZE=0x01322000u;
static const U64 INPUT_CALL_RVA=0x57787ull;
static const U64 INPUT_SLOT_RVA=0x85FF78ull;
static const U8 INPUT_CALL_SIGNATURE[6]={0xff,0x15,0xeb,0x87,0x80,0x00};
static const U64 BATTLE_MANAGER_RVA=0x06449D8ull;
static const U64 ACTOR_ARRAY_RVA=0x12CECD8ull;
static const U64 ACTOR_COUNT_RVA=0x12CECE8ull;

typedef void (*GetInputInfoFn)(native_input::Record*,int,int);
static HMODULE g_self=0;
static HMODULE g_systemVersion=0;
static HANDLE g_log=INVALID_HANDLE_VALUE;
static U8* g_native=0;
static void* volatile* g_inputSlot=0;
static GetInputInfoFn g_originalInput=0;
static native_input::Sequencer g_sequence;
static volatile U32 g_installed=0;
static volatile U32 g_reinstalled=0;
static volatile U32 g_inputCountMismatch=0;

// 不使用 C 运行时的简单初始化，确保 DLL 只依赖 Windows 内核基础 API。
extern "C" void* memset(void* ptr,int v,U64 n){
    volatile U8* p=(volatile U8*)ptr;
    for(U64 i=0;i<n;++i)p[i]=(U8)v;
    return ptr;
}
static void writeText(const char* text){
    if(g_log==INVALID_HANDLE_VALUE)return;
    U32 n=0;while(text[n])++n;
    U32 done=0;WriteFile(g_log,text,n,&done,0);
}
static void writeDec(U32 value){
    char data[16],backwards[16];U32 n=0,k=0;
    do{backwards[n++]=(char)('0'+value%10);value/=10;}while(value);
    while(n)data[k++]=backwards[--n];data[k]=0;writeText(data);
}

static bool matchBytes(const U8* p,const U8* expected,U32 count);

// 技能设置页面左侧的最后两行使用独立绘制循环，不与菜单其余四行共用此分支。
// 原版先绘制 LB 图标，再通过图标类型 0x64 / 0x65 画出 B / A。
// 原生图标系统同时接受类型 6（LT）和 7（RT），因此只需：
// ① 跳过 LB 绘制；② 将 B/A 图标类型改为原生 LT/RT 图标类型。
// 原版 `movaps xmm1, xmm13` 必须保留：xmm13 的 44.5 是屏幕横坐标，
// 不是组合键之间的间距。清零会使替换图标跑到屏幕左边缘。
// 两处补丁仅涉及最后两行的图标选择，不修改输入、技能配置或其他菜单。
struct MenuPatchSite {
    U32 rva;
    U8 length;
    U8 expected[5];
    U8 replacement[5];
};
static const MenuPatchSite MENU_PATCHES[2]={
    // 不绘制原版组合提示左侧的 LB 图标，防止与新图标重叠。
    {0x22589Eu,5,{0xE8,0x6D,0xDB,0xDE,0xFF},{0x90,0x90,0x90,0x90,0x90}},
    // 两行的原 B/A 图标直接改用现成 LT/RT 图标，保留原版横坐标 44.5。
    {0x2258E6u,3,{0x80,0xC1,0x64,0,0},{0x80,0xC1,0x06,0,0}},
};
static U32 g_menuPatchInstalled=0;

// 按目标 GameNative 的原始指令逐字节检查。其他 MOD 占用这些地址时放弃图标修改。
// 每改完一处立即恢复原页面保护，失败时尽量回滚，保证不影响游戏输入模块。
static bool patchMenuBytes(U8* native,const MenuPatchSite& site,bool enable){
    U8* destination=native+site.rva;
    U32 originalProtection=0;
    if(!VirtualProtect(destination,site.length,PAGE_EXECUTE_READWRITE,&originalProtection))return false;
    const U8* wanted=enable?site.replacement:site.expected;
    for(U32 i=0;i<site.length;++i)destination[i]=wanted[i];
    FlushInstructionCache(GetCurrentProcess(),destination,site.length);
    U32 ignored=0;
    return VirtualProtect(destination,site.length,originalProtection,&ignored)!=0;
}
static bool installMenuIcons(U8* native){
    for(U32 i=0;i<2;++i){
        const MenuPatchSite& site=MENU_PATCHES[i];
        if(!matchBytes(native+site.rva,site.expected,site.length))return false;
    }
    for(U32 i=0;i<2;++i){
        if(!patchMenuBytes(native,MENU_PATCHES[i],true)){
            // 出错时将已经改写的指令恢复成原版，避免只有一行发生变化。
            for(U32 j=0;j<=i;++j)patchMenuBytes(native,MENU_PATCHES[j],false);
            return false;
        }
    }
    g_menuPatchInstalled=1;
    return true;
}

static bool ownLogPath(wchar_t* out,U32 cap){
    U32 n=GetModuleFileNameW(g_self,out,cap);
    if(n<2||n>=cap)return false;
    while(n&&out[n-1]!=L'\\'&&out[n-1]!=L'/')--n;
    const wchar_t name[]=L"TalesTriggerMod.log";
    U32 i=0;while(name[i]&&n+i+1<cap){out[n+i]=name[i];++i;}
    if(name[i])return false;out[n+i]=0;return true;
}
// 参数解析是纯函数，方便在不运行 Windows 游戏时独立回归测试。
static bool logSwitchPresent(){
    return native_log::hasLogSwitch(GetCommandLineW());
}

static bool matchBytes(const U8* p,const U8* expected,U32 count){
    for(U32 i=0;i<count;++i)if(p[i]!=expected[i])return false;
    return true;
}
static bool verifyNative(U8* image){
    if(!image||image[0]!='M'||image[1]!='Z')return false;
    U32 pe=*(const U32*)(image+0x3c);
    if(pe<0x40||pe>0x600||*(const U32*)(image+pe)!=0x4550u)return false;
    if(*(const U32*)(image+pe+8)!=IMAGE_STAMP)return false;
    if(*(const U32*)(image+pe+24+56)!=IMAGE_SIZE)return false;
    if(!matchBytes(image+INPUT_CALL_RVA,INPUT_CALL_SIGNATURE,6))return false;
    // 固定五组「逻辑记录下标 → 游戏操作位」指令都要匹配。
    // 记录中的 A/B/LB/LT/RT 下标由实机观察确认；若游戏更新映射，立即停用。
    static const U64 addresses[5]={0x5D451ull,0x5D433ull,0x5D4ABull,0x5D4E7ull,0x5D501ull};
    static const U8 signatures[5][16]={
        {0x80,0xb8,0xa8,0x00,0x00,0x00,0x00,0x74,0x07,0x81,0x4b,0x04,0x00,0x20,0x00,0x00},
        {0x80,0xb8,0xc0,0x00,0x00,0x00,0x00,0x74,0x07,0x81,0x4b,0x04,0x00,0x40,0x00,0x00},
        {0x80,0xb8,0x20,0x01,0x00,0x00,0x00,0x74,0x07,0x81,0x4b,0x04,0x00,0x01,0x00,0x00},
        {0x80,0xb8,0x38,0x01,0x00,0x00,0x00,0x74,0x07,0x81,0x4b,0x04,0x00,0x00,0x04,0x00},
        {0x80,0xb8,0x80,0x01,0x00,0x00,0x00,0x74,0x07,0x81,0x4b,0x04,0x00,0x00,0x08,0x00}
    };
    for(U32 i=0;i<5;++i){
        if(!matchBytes(image+addresses[i],signatures[i],16))return false;
    }
    return true;
}

// 必须同时存在游戏自己的战斗帧管理器、活动角色数组和角色数量。
// 无法证明有效时立刻中止序列，不向战斗外场景发送新的虚拟按下事件。
// 这里的条件尚需实机验证全部场景覆盖性，不把它冒称为已验证的战斗状态枚举。
static bool isBattleActive(){
    if(!g_native)return false;
    if(!*(volatile U64*)(g_native+BATTLE_MANAGER_RVA))return false;
    if(!*(volatile U64*)(g_native+ACTOR_ARRAY_RVA))return false;
    U8 n=*(volatile U8*)(g_native+ACTOR_COUNT_RVA);
    return n>=1&&n<=13;
}

// 挂接游戏自行注册的 Unity 回调：先调用原函数，随后只改变游戏即将消费的三个按钮。
// 当前玩家以外的记录、摇杆、触摸或键盘的硬件输入全部由原游戏保持。
static void hookedInput(native_input::Record* list,int count,int player){
    GetInputInfoFn original=g_originalInput;
    if(original)original(list,count,player);
    if(!original||!list)return;
    if(count!=native_input::RECORD_COUNT){++g_inputCountMismatch;return;}
    if(player!=0)return;
    g_sequence.step(list,isBattleActive());
}

// 使用指针 CAS，避免和 Unity 在运行中重新注册回调时互相覆盖。
// 新注册出现时更新原函数指针；原函数回调完成之后才能提交事件序列。
static bool ensureHook(){
    if(!g_inputSlot)return false;
    void* now=*g_inputSlot;
    if(!now||now==(void*)hookedInput)return now==(void*)hookedInput;
    g_originalInput=(GetInputInfoFn)now;
    void* result=_InterlockedCompareExchangePointer((void* volatile*)g_inputSlot,(void*)hookedInput,now);
    if(result==now){
        if(g_installed)++g_reinstalled;
        g_installed=1;return true;
    }
    return false;
}

// 原版 UnityPlayer 依赖系统 Version API，必须透明转发以免影响游戏启动。
static HMODULE systemVersion(){
    if(g_systemVersion)return g_systemVersion;
    wchar_t path[520]={};U32 n=GetSystemDirectoryW(path,500);
    if(!n||n>=500)return 0;
    const wchar_t suffix[]=L"\\version.dll";
    for(U32 i=0;suffix[i]&&n+i<519;++i){path[n+i]=suffix[i];path[n+i+1]=0;}
    g_systemVersion=LoadLibraryW(path);
    return g_systemVersion;
}
static FARPROC versionApi(LPCSTR name){HMODULE m=systemVersion();return m?GetProcAddress(m,name):0;}
EXPORT U32 WINAPI GetFileVersionInfoSizeA(LPCSTR a,U32* b){using F=U32(WINAPI*)(LPCSTR,U32*);F f=(F)versionApi("GetFileVersionInfoSizeA");return f?f(a,b):0;}
EXPORT U32 WINAPI GetFileVersionInfoSizeW(LPCWSTR a,U32* b){using F=U32(WINAPI*)(LPCWSTR,U32*);F f=(F)versionApi("GetFileVersionInfoSizeW");return f?f(a,b):0;}
EXPORT BOOL WINAPI GetFileVersionInfoA(LPCSTR a,U32 b,U32 c,void* d){using F=BOOL(WINAPI*)(LPCSTR,U32,U32,void*);F f=(F)versionApi("GetFileVersionInfoA");return f?f(a,b,c,d):0;}
EXPORT BOOL WINAPI GetFileVersionInfoW(LPCWSTR a,U32 b,U32 c,void* d){using F=BOOL(WINAPI*)(LPCWSTR,U32,U32,void*);F f=(F)versionApi("GetFileVersionInfoW");return f?f(a,b,c,d):0;}
EXPORT BOOL WINAPI VerQueryValueA(const void* a,LPCSTR b,void** c,U32* d){using F=BOOL(WINAPI*)(const void*,LPCSTR,void**,U32*);F f=(F)versionApi("VerQueryValueA");return f?f(a,b,c,d):0;}
EXPORT BOOL WINAPI VerQueryValueW(const void* a,LPCWSTR b,void** c,U32* d){using F=BOOL(WINAPI*)(const void*,LPCWSTR,void**,U32*);F f=(F)versionApi("VerQueryValueW");return f?f(a,b,c,d):0;}
EXPORT U32 WINAPI GetFileVersionInfoSizeExA(U32 f,LPCSTR a,U32* b){using F=U32(WINAPI*)(U32,LPCSTR,U32*);F p=(F)versionApi("GetFileVersionInfoSizeExA");return p?p(f,a,b):0;}
EXPORT U32 WINAPI GetFileVersionInfoSizeExW(U32 f,LPCWSTR a,U32* b){using F=U32(WINAPI*)(U32,LPCWSTR,U32*);F p=(F)versionApi("GetFileVersionInfoSizeExW");return p?p(f,a,b):0;}
EXPORT BOOL WINAPI GetFileVersionInfoExA(U32 f,LPCSTR a,U32 b,U32 c,void* d){using F=BOOL(WINAPI*)(U32,LPCSTR,U32,U32,void*);F p=(F)versionApi("GetFileVersionInfoExA");return p?p(f,a,b,c,d):0;}
EXPORT BOOL WINAPI GetFileVersionInfoExW(U32 f,LPCWSTR a,U32 b,U32 c,void* d){using F=BOOL(WINAPI*)(U32,LPCWSTR,U32,U32,void*);F p=(F)versionApi("GetFileVersionInfoExW");return p?p(f,a,b,c,d):0;}


// 后台线程仅用于验证游戏版本、安装原生回调和读取诊断计数。
// 不在回调中写磁盘，避免影响游戏每帧输入处理延迟。
static U32 WINAPI worker(void*) {
    // 默认不打开任何日志文件。只有启动参数中存在独立 --log，才进入诊断模式。
    // 采用追加写入，避免退出阶段短暂重载 DLL 时覆盖本次完整游戏记录。
    if(logSwitchPresent()){
        wchar_t path[520]={};
        if(ownLogPath(path,520))
            g_log=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,0,
                              OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
    }
    if(g_log!=INVALID_HANDLE_VALUE){
        writeText("\r\n========== 新启动会话 / 进程=");
        writeDec(GetCurrentProcessId());
        writeText(" ==========\r\n");
        writeText("TalesTriggerMod v0.5.3-test2 / 技能菜单图标定位修正；可选日志\r\n");
        writeText("[时序] 第1帧 LB按下；第2帧 LB保持+A/B按下；第3帧 A/B松开；第4帧 LB松开。\r\n");
        writeText("[映射] LT->LB+B；RT->LB+A；仅使用游戏提供的原生输入记录。\r\n");
        writeText("[日志] 已检测到独立 --log 参数；本次使用追加写入。\r\n");
    }
    for(U32 i=0;i<300;++i){
        g_native=(U8*)GetModuleHandleW(L"GameNative.dll");
        if(g_native)break;
        Sleep(100);
    }
    if(!verifyNative(g_native)){writeText("[停用] 目标游戏版本不匹配，保留全部原版输入。\r\n");return 0;}
    writeText("[验证] 原版 GameNative 版本和 Unity 输入回调调用指令匹配。\r\n");
    // 独立安装仅作用于技能菜单最后两行的两处绘制补丁。
    // 这不是输入 Hook，失败时也不会改变已验收的 LT/RT 出招时序。
    if(installMenuIcons(g_native)){
        writeText("[技能菜单] 已将最后两行的双图标绘制改为原生 LT、RT。\r\n");
    }else{
        writeText("[技能菜单] 原始图标指令不匹配或写入失败，保持原版 UI。\r\n");
    }
    g_inputSlot=(void* volatile*)(g_native+INPUT_SLOT_RVA);
    U32 reportCount=0;
    U32 previous[14]={};
    const char* labels[14]={
        "[原生输入帧] ", "[LT按下事件] ", "[RT按下事件] ",
        "[LT开始时序] ", "[RT开始时序] ",
        "[LT四阶段完成] ", "[RT四阶段完成] ",
        "[序列中止] ", "[排队溢出] ", "[等待面键空闲] ", "[战斗外扳机事件] ",
        "[回调记录数异常] ", "[回调重新注册] ", "[等待超期丢弃] "
    };
    for(;;){
        bool installed=ensureHook();
        if(installed&&reportCount==0){
            writeText("[安装] 原生 GetInputInfo 回调已挂接；不使用外部手柄接口。\r\n");
            reportCount=1;
        }
        Sleep(50);
        ++reportCount;
        if(reportCount%100!=0||g_log==INVALID_HANDLE_VALUE)continue;
        const U32 counts[14]={
            g_sequence.callbacks,g_sequence.ltPress,g_sequence.rtPress,
            g_sequence.acceptedLT,g_sequence.acceptedRT,
            g_sequence.completedLT,g_sequence.completedRT,
            g_sequence.aborted,g_sequence.queueOverflow,g_sequence.waitingForFaceRelease,g_sequence.outsideBattle,
            g_inputCountMismatch,g_reinstalled,g_sequence.expiredRequests
        };
        for(U32 i=0;i<14;++i){
            if(previous[i]==counts[i])continue;
            previous[i]=counts[i];writeText(labels[i]);writeDec(counts[i]);writeText("\r\n");
        }
    }
}
// DLL 的装载入口只创建后台安装线程，不在 DllMain 里修改游戏输入或文件。
extern "C" BOOL WINAPI DllMain(HMODULE self,U32 reason,void*){
    if(reason==DLL_PROCESS_ATTACH){
        g_self=self;DisableThreadLibraryCalls(self);
        HANDLE h=CreateThread(0,0,worker,0,0,0);
        if(h)CloseHandle(h);
    }
    return 1;
}
