/* WRC4 的独立可选质量改进：启动器、联网配置、启动状态机和日志。所有游戏文件只读。 */
#if defined(_WIN32) && !defined(WRC4_CROSS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
/* 交叉构建没有 Windows SDK；此处只声明使用到的 Win32 x86 ABI。 */
typedef unsigned long DWORD;
typedef int BOOL;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *LPVOID;
typedef unsigned short WCHAR;
#define WINAPI __stdcall
#define DLL_PROCESS_ATTACH 1
#define TRUE 1
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_READWRITE 4
#define INVALID_HANDLE_VALUE ((HANDLE)-1)
#define FILE_APPEND_DATA 4
#define FILE_SHARE_READ 1
#define OPEN_ALWAYS 4
#define CREATE_ALWAYS 2
#define GENERIC_WRITE 0x40000000UL
#define FILE_ATTRIBUTE_NORMAL 0x80
#define API __declspec(dllimport)
API HMODULE WINAPI GetModuleHandleW(const WCHAR *);
API void *WINAPI GetProcAddress(HMODULE,const char *);
API BOOL WINAPI VirtualProtect(void *,unsigned long,DWORD,DWORD *);
API BOOL WINAPI FlushInstructionCache(HANDLE,const void *,unsigned long);
API HANDLE WINAPI GetCurrentProcess(void);
API void WINAPI OutputDebugStringW(const WCHAR *);
API DWORD WINAPI GetModuleFileNameW(HMODULE,WCHAR *,DWORD);
API HANDLE WINAPI CreateFileW(const WCHAR *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
API BOOL WINAPI WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
API BOOL WINAPI CloseHandle(HANDLE);
API BOOL WINAPI DeleteFileW(const WCHAR *);
API HANDLE WINAPI GetProcessHeap(void);
API void *WINAPI HeapAlloc(HANDLE,DWORD,unsigned long);
API BOOL WINAPI HeapFree(HANDLE,DWORD,void *);
API unsigned int WINAPI GetPrivateProfileIntW(const WCHAR *,const WCHAR *,int,const WCHAR *);
#endif

#include "onlineconfig.h"
#include "introconfig.h"

typedef unsigned char Byte;
typedef int (__cdecl *ShowDialogFn)(int,void *);
typedef HANDLE (WINAPI *SetDpiFn)(HANDLE);
static ShowDialogFn original_show;
static Byte *launcher;
static HMODULE self;
static int installed;
static int resolution_enabled=1, dpi_enabled=1, offline_enabled=0;
static int intro_enabled=0, log_enabled=0;

/* 使用本插件实际文件名生成同目录的 INI 或日志路径。只替换最后一个扩展名，
   不受 ASI 改名、游戏工作目录及父目录中句点的影响。 */
static int sibling_path(WCHAR *path,DWORD capacity,const WCHAR *suffix) {
    DWORD len=GetModuleFileNameW(self,path,capacity), stem, i=0;
    if(!len || len>=capacity) return 0;
    stem=len;
    while(stem && path[stem-1]!='\\' && path[stem-1]!='/') {
        if(path[stem-1]=='.') { len=stem-1; break; }
        --stem;
    }
    while(suffix[i]) {
        if(len+i+1>=capacity) return 0;
        path[len+i]=suffix[i]; ++i;
    }
    path[len+i]=0;
    return 1;
}

/* 启动前只读取同名配置。缺少 INI 时仅启用两项显示修复；
   联网、片头和日志必须明确开启，不自动生成或改写配置文件。 */
static void read_config(void) {
    WCHAR path[1024];
    if(!sibling_path(path,1024,L".ini")) return;
    resolution_enabled=GetPrivateProfileIntW(L"Launcher",L"UnlockResolution",1,path)==1;
    dpi_enabled=GetPrivateProfileIntW(L"Launcher",L"FixDPI",1,path)==1;
    offline_enabled=GetPrivateProfileIntW(L"Network",L"SkipOnline",0,path)==1;
    intro_enabled=GetPrivateProfileIntW(L"Game",L"SkipIntro",0,path)==1;
    log_enabled=GetPrivateProfileIntW(L"Debug",L"EnableLog",0,path)==1;
}

/* 每次装载先清理同名旧日志。关闭时只尝试删除，不创建文件；开启时
   使用 CREATE_ALWAYS 保证不会追加到旧文件。重置失败就禁用日志，避免
   混合两个会话的数据。日志文件权限不影响任何游戏修复。 */
static void reset_log(void) {
    WCHAR path[1024];
    HANDLE file;
    if(!sibling_path(path,1024,L".log")) { log_enabled=0; return; }
    DeleteFileW(path);
    if(!log_enabled) return;
    file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,0,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
    if(file==INVALID_HANDLE_VALUE) { log_enabled=0; return; }
    CloseHandle(file);
}

/* 日志采用与 ASI 一致的文件名，UTF-8 保存中文。关闭时不执行任何日志文件打开操作。 */
static void log_line(const char *message) {
    WCHAR path[1024];
    DWORD written;
    unsigned int n=0;
    HANDLE file;
    if(!log_enabled || !sibling_path(path,1024,L".log")) return;
    file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,0,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
    if(file==INVALID_HANDLE_VALUE) return;
    while (message[n]) ++n;
    WriteFile(file,message,n,&written,0);
    WriteFile(file,"\r\n",2,&written,0);
    CloseHandle(file);
}

/* 比较原始指令字节，避免把其他版本的未知代码当成相同功能修改。 */
static int matches(const Byte *p,const Byte *expected,unsigned int length) {
    unsigned int i;
    for (i=0;i<length;++i) if(p[i]!=expected[i]) return 0;
    return 1;
}
static void put(Byte *p,const Byte *value,unsigned int length) {
    unsigned int i;
    for(i=0;i<length;++i) p[i]=value[i];
}

/* BML 读取完成后，原生函数根据文件头建立节点对象。对象 +0x211C 指向
   原始文件缓冲区，+0x2120 是已读取的整个文件长度。此时修改资源不会
   依赖 MIX 压缩类型、压缩流边界或物理位置。目标以完整指纹识别。
   原函数是无栈参数的 thiscall：ECX 传对象。fastcall 的第二寄存器参数
   只是占位，原函数不依赖 EDX 的输入值，调用者栈与原调用一致。 */
typedef void (__fastcall *BuildBmlFn)(void *,void *);
static BuildBmlFn original_build_bml;

static void __fastcall build_bml_hook(void *object,void *unused_edx) {
    if(object) {
        Byte *data=*(Byte **)((Byte *)object+0x211c);
        DWORD size=*(DWORD *)((Byte *)object+0x2120);
        /* 自动联网入口只在主菜单状态机中改道。保留原始登录状态和手动在线入口，
           不修改底层网络配置；只有完整目标指纹一致时才分配临时缓冲区。 */
        if(offline_enabled && data && size==ONLINE_SIZE) {
            if(online_hash(data,size)==ONLINE_HASH) {
                HANDLE heap=GetProcessHeap();
                Byte *scratch=heap?(Byte *)HeapAlloc(heap,0,ONLINE_SIZE):0;
                if(scratch) {
                    if(patch_online(data,size,scratch))
                        log_line("[成功] MAINMENU.BML 已修改：跳过自动登录和在线统计下载，保留存档、标题页及邀请检查。");
                    else log_line("[失败] 主菜单状态机校验失败，保留原版联网流程。");
                    HeapFree(heap,0,scratch);
                } else log_line("[失败] 无法分配主菜单状态机临时缓冲区，保留原版。");
            } else if(online_hash(data,size)!=ONLINE_PATCHED_HASH) {
                log_line("[诊断] BML 长度与主菜单一致但内容指纹不匹配，未修改。");
            }
        }
        if(intro_enabled && data && size==INTRO_SIZE && intro_hash(data,size)==INTRO_HASH) {
            /* 仅目标命中才申请临时空间；构建新资源失败时继续解析原版。 */
            HANDLE heap=GetProcessHeap();
            Byte *scratch=heap?(Byte *)HeapAlloc(heap,0,INTRO_SIZE):0;
            if(scratch) {
                if(patch_intro(data,size,scratch))
                    log_line("[成功] INITPHASE.BML 已修改：跳过四段启动视频，版权和自动存档提示缩短为 1ms，保留初始化及标题页。");
                else log_line("[失败] 片头配置校验失败，保留原版启动流程。");
                HeapFree(heap,0,scratch);
            } else log_line("[失败] 无法分配片头配置临时缓冲区，保留原版。");
        }
    }
    /* 无论是否命中，始终执行游戏原生 BML 对象构建，不能省略初始化。 */
    original_build_bml(object,unused_edx);
}

/* CALL 之前已经完成完整文件读取，随后 ECX 装入 BML 文档对象。
   同时核对调用上下文和被调用函数的字段读取序列，避免其他 EXE 版本误写。 */
static void install_bml_hook(Byte *exe) {
    static const Byte context[]={0x8b,0x87,0x20,0x21,0,0,0x8b,0x8f,0x1c,0x21,0,0,0x8b,0x16,0x8b,0x52,0x60,0x83,0xc4,0x0c,0x6a,0x01,0x50,0x51,0x8b,0xce,0xff,0xd2,0x8b,0xcf,0xe8,0xb4,0xd4,0xff,0xff,0x8b,0x06,0x8b,0x50,0x04};
    static const Byte entry[]={0x56,0x8b,0xf1,0x8b,0x86,0x1c,0x21,0,0,0x8b,0x48,0x08,0x57,0x8d,0x78,0x0c};
    Byte *site=exe+0x7ece67;
    DWORD previous,ignored,relative;
    if(!matches(exe+0x7ece49,context,sizeof(context)) || !matches(exe+0x7ea320,entry,sizeof(entry))) {
        log_line("[失败] BML 节点构建调用签名不匹配，未安装该钩子。"); return;
    }
    original_build_bml=(BuildBmlFn)(exe+0x7ea320);
    if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&previous)) {
        log_line("[失败] 无法接管 BML 节点构建调用。"); return;
    }
    /* 仅替换 CALL 的目标位移，原有返回地址和指令长度均不变。 */
    relative=(DWORD)(unsigned long)build_bml_hook-(DWORD)(unsigned long)(site+5);
    put(site+1,(const Byte *)&relative,4);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    if(!VirtualProtect(site,5,previous,&ignored)) log_line("[警告] BML 调用点保护恢复失败。");
    log_line("[成功] 已接管 BML 节点构建前的读取路径，等待目标资源；安装成功不代表目标已命中。");
}

/* 三个分支位于同一代码页。先整体校验，再一次改变页权限并写入。 */
static int patch_modes(void) {
    static const Byte old_block[]={0x81,0xff,0x80,0x25,0,0,0x77,0x0c,0xc6,0x45,0xf3,0,0x81,0xf9,0xb0,0x04,0,0,0x76,0x04,0xc6,0x45,0xf3,0x01};
    static const Byte old_ratio[]={0x0f,0x85,0x45,0x01,0,0};
    static const Byte skip_width[]={0x90,0x90};
    static const Byte skip_height[]={0xeb,0x04};
    static const Byte skip_ratio[]={0x90,0x90,0x90,0x90,0x90,0x90};
    static const Byte old_minimum[]={0x81,0xff,0x80,0x02,0,0,0x72,0x0c,0x81,0xf9,0xe0,0x01,0,0,0x72,0x04};
    DWORD previous,ignored;
    Byte *page=launcher+0x1a591;
    if(installed) return 1;
    if(!matches(page,old_block,sizeof(old_block)) ||
       !matches(launcher+0x1a5a9,old_minimum,sizeof(old_minimum)) ||
       !matches(launcher+0x1a5ff,old_ratio,sizeof(old_ratio))) {
        log_line("[失败] 分辨率过滤指令不匹配，保持原始逻辑。");
        return 0;
    }
    if(!VirtualProtect(page,0x74,PAGE_EXECUTE_READWRITE,&previous)) {
        log_line("[失败] 无法修改启动器代码页。");
        return 0;
    }
    /* 不跳向宽度超限分支；高度比较后始终跳过超限标记。 */
    put(launcher+0x1a597,skip_width,sizeof(skip_width));
    put(launcher+0x1a5a3,skip_height,sizeof(skip_height));
    /* 保留原宽高比计算，只跳过最终的宽高比拒绝分支。 */
    put(launcher+0x1a5ff,skip_ratio,sizeof(skip_ratio));
    FlushInstructionCache(GetCurrentProcess(),page,0x74);
    if(!VirtualProtect(page,0x74,previous,&ignored)) log_line("[警告] 无法恢复代码页保护。");
    installed=1;
    log_line("[成功] 已解除宽度、高度及宽高比过滤；保留设备原生枚举和最小分辨率限制。");
    return 1;
}

/* 仅在原启动器运行期间临时使用 DPI 不感知上下文。系统按 96 DPI
   计算旧控件，再统一缩放整窗，避免字体变大而固定布局不变。 */
static int __cdecl show_hook(int flag,void *settings) {
    HMODULE user=GetModuleHandleW(L"user32.dll");
    SetDpiFn set_dpi=user?(SetDpiFn)GetProcAddress(user,"SetThreadDpiAwarenessContext"):0;
    HANDLE previous=0;
    int result;
    if(resolution_enabled) patch_modes();
    if(dpi_enabled && set_dpi) {
        previous=set_dpi((HANDLE)-1);
        if(previous) log_line("[成功] 启动器线程已使用 DPI 不感知模式。");
        else log_line("[警告] 无法切换线程 DPI 模式，继续原始启动器。");
    } else if(dpi_enabled) log_line("[警告] 系统不支持线程 DPI 模式切换。");
    /* 原函数为 cdecl，参数与返回值均原样传递，不改动配置内容。 */
    result=original_show(flag,settings);
    if(previous) {
        if(set_dpi(previous)) log_line("[成功] 已恢复启动器调用前的线程 DPI 模式。");
        else log_line("[警告] 恢复线程 DPI 模式失败。");
    }
    return result;
}

/* 主程序入口前已静态加载启动器。按独立开关接管 BML 构建调用点或 IAT 槽，
   不启动后台线程，不依赖等待时间，也不在加载器锁内调用 UI。 */
static void install_hook(void) {
    Byte *exe=(Byte *)GetModuleHandleW(0);
    DWORD previous,ignored;
    void **slot;
    static const Byte call_bytes[]={0xff,0x15,0xa4,0x2a,0xe2,0x00,0x83,0xc4,0x08,0x83,0xf8,0x02};
    static const Byte show_bytes[]={0x55,0x8b,0xec,0xb8,0x24,0x43,0,0};
    /* 先独立验证主程序映像，离线功能不依赖启动器 DLL 的版本。 */
    if(!exe || (unsigned long)exe!=0x400000UL || *(unsigned short *)exe!=0x5a4d) {
        log_line("[失败] 未找到受支持的 EXE。"); return;
    }
    {
        Byte *e=exe+*(DWORD *)(exe+0x3c);
        if(*(DWORD *)e!=0x4550 || *(DWORD *)(e+0x50)!=0xda4000) {
            log_line("[失败] EXE 映像版本不匹配。"); return;
        }
    }
    if(!offline_enabled) log_line("[配置] SkipOnline=0，不修改主菜单联网状态机。");
    /* 两个资源功能独立判断；全部关闭才不接管共用 BML 入口。 */
    if(offline_enabled || intro_enabled) install_bml_hook(exe);
    else log_line("[配置] SkipOnline=0 且 SkipIntro=0，未安装 BML 钩子。");
    if(!resolution_enabled && !dpi_enabled) {
        log_line("[配置] 两项启动器修复均已关闭。"); return;
    }
    launcher=(Byte *)GetModuleHandleW(L"LauncherDialogDLL.dll");
    if(!launcher || *(unsigned short *)launcher!=0x5a4d) {
        log_line("[失败] 未找到受支持的启动器 DLL。"); return;
    }
    {
        Byte *l=launcher+*(DWORD *)(launcher+0x3c);
        if(*(DWORD *)l!=0x4550 || *(DWORD *)(l+0x50)!=0xd19000) {
            log_line("[失败] 启动器 DLL 映像版本不匹配。"); return;
        }
    }
    if(!matches(exe+0x1814,call_bytes,sizeof(call_bytes)) ||
       !matches(launcher+0xe150,show_bytes,sizeof(show_bytes))) {
        log_line("[失败] 启动器调用签名不匹配。"); return;
    }
    slot=(void **)(exe+0xa22aa4);
    original_show=(ShowDialogFn)GetProcAddress((HMODULE)launcher,"ShowConfigurationDialog");
    if(!original_show || (Byte *)original_show!=launcher+0xe150 || *slot!=(void *)original_show) {
        log_line("[失败] 启动器导入槽不匹配或已被接管。"); return;
    }
    if(!VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&previous)) {
        log_line("[失败] 无法接管启动器导入槽。"); return;
    }
    *slot=(void *)show_hook;
    if(!VirtualProtect(slot,sizeof(*slot),previous,&ignored)) log_line("[警告] 导入槽保护恢复失败。");
    log_line("[成功] 已接管启动器调用。");
}

BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID reserved) {
    (void)reserved;
    if(reason==DLL_PROCESS_ATTACH) {
        self=module;
        read_config();
        reset_log();
        log_line("[启动] WRC4QOL v0.1-test4");
        log_line("[配置] EnableLog=1");
        log_line(resolution_enabled?"[配置] UnlockResolution=1":"[配置] UnlockResolution=0");
        log_line(dpi_enabled?"[配置] FixDPI=1":"[配置] FixDPI=0");
        log_line(offline_enabled?"[配置] SkipOnline=1":"[配置] SkipOnline=0");
        log_line(intro_enabled?"[配置] SkipIntro=1":"[配置] SkipIntro=0");
        install_hook();
    }
    return TRUE;
}
