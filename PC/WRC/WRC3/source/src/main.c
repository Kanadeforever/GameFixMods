/* WRC3QOL：为 WRC 3 提供独立、可配置的启动器及兼容性修复。
 * 所有补丁都只修改当前进程内存，不改写 WRC3.exe、DLL 或 MIX 文件。
 */
#if defined(_WIN32) && !defined(WRC3_CROSS)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
/* 交叉构建不依赖 Windows SDK；这里只声明实际使用的 Win32 x86 ABI。 */
typedef unsigned long DWORD;
typedef int BOOL;
typedef void *HANDLE, *HMODULE, *HINSTANCE, *LPVOID;
typedef unsigned short WCHAR;
typedef long LONG;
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
API BOOL WINAPI VirtualProtect(void *,DWORD,DWORD,DWORD *);
API void *WINAPI VirtualAlloc(void *,DWORD,DWORD,DWORD);
API BOOL WINAPI FlushInstructionCache(HANDLE,const void *,DWORD);
API HANDLE WINAPI GetCurrentProcess(void);
API DWORD WINAPI GetModuleFileNameW(HMODULE,WCHAR *,DWORD);
API HANDLE WINAPI CreateFileW(const WCHAR *,DWORD,DWORD,void *,DWORD,DWORD,HANDLE);
API BOOL WINAPI WriteFile(HANDLE,const void *,DWORD,DWORD *,void *);
API BOOL WINAPI CloseHandle(HANDLE);
API BOOL WINAPI DeleteFileW(const WCHAR *);
API LONG WINAPI InterlockedIncrement(volatile LONG *);
API LONG WINAPI InterlockedExchange(volatile LONG *, LONG);
API LONG WINAPI InterlockedCompareExchange(volatile LONG *, LONG, LONG);
API unsigned int WINAPI GetPrivateProfileIntW(const WCHAR *,const WCHAR *,int,const WCHAR *);
API DWORD WINAPI GetPrivateProfileSectionW(const WCHAR *,WCHAR *,DWORD,const WCHAR *);
API HANDLE WINAPI GetProcessHeap(void);
API void *WINAPI HeapAlloc(HANDLE,DWORD,DWORD);
API BOOL WINAPI HeapFree(HANDLE,DWORD,void *);
#endif

typedef unsigned char Byte;
typedef int (__cdecl *ShowDialogFn)(int,void *);
typedef HANDLE (WINAPI *SetDpiFn)(HANDLE);
typedef void (__fastcall *BuildBmlFn)(void *,void *);

typedef struct BmlStringEdit {
    DWORD offset;
    DWORD capacity;
    const char *expected;
    const char *replacement;
} BmlStringEdit;

#include "bmlconfig.h"

/* 保存本插件自己的模块句柄，配置和日志始终从 ASI 实际路径派生。 */
static HINSTANCE self_module;
static ShowDialogFn original_show;
static BuildBmlFn original_build_bml;
static int unlock_resolution=1;
static int fix_dpi=1;
static int ignore_data_mix_modified=1;
static int skip_online=1;
static int skip_intro=1;
static int enable_log=1;

/* 根据 ASI 路径生成同目录文件名，不受游戏当前工作目录影响。 */
static int sibling_path(WCHAR *path,DWORD capacity,const WCHAR *suffix) {
    DWORD length=GetModuleFileNameW(self_module,path,capacity);
    DWORD stem=length;
    DWORD index=0;
    if(!length || length>=capacity) return 0;
    while(stem && path[stem-1]!='\\' && path[stem-1]!='/') {
        if(path[stem-1]=='.') { length=stem-1; break; }
        --stem;
    }
    while(suffix[index]) {
        if(length+index+1>=capacity) return 0;
        path[length+index]=suffix[index];
        ++index;
    }
    path[length+index]=0;
    return 1;
}

/* 只读取与 ASI 同名的 INI；未提供配置文件时启用本版本全部已验收目标。 */
static void read_config(void) {
    WCHAR path[1024];
    if(!sibling_path(path,1024,L".ini")) return;
    unlock_resolution=GetPrivateProfileIntW(L"Launcher",L"UnlockResolution",1,path)==1;
    fix_dpi=GetPrivateProfileIntW(L"Launcher",L"FixDPI",1,path)==1;
    ignore_data_mix_modified=GetPrivateProfileIntW(L"Compatibility",L"IgnoreDataMixModified",1,path)==1;
    skip_online=GetPrivateProfileIntW(L"Network",L"SkipOnline",1,path)==1;
    skip_intro=GetPrivateProfileIntW(L"Game",L"SkipIntro",1,path)==1;
    enable_log=GetPrivateProfileIntW(L"Debug",L"EnableLog",1,path)==1;
}

/* 每次启动先删除上次日志。关闭日志时不创建新文件，也不影响补丁执行。 */
static void reset_log(void) {
    WCHAR path[1024];
    HANDLE file;
    if(!sibling_path(path,1024,L".log")) { enable_log=0; return; }
    DeleteFileW(path);
    if(!enable_log) return;
    file=CreateFileW(path,GENERIC_WRITE,FILE_SHARE_READ,0,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
    if(file==INVALID_HANDLE_VALUE) { enable_log=0; return; }
    CloseHandle(file);
}

/* 模块黑名单在常规日志点汇总加载器回调中的重复计数。 */
static void moduleblock_flush_stats(void);

/* 日志以 UTF-8 写入；关闭日志时不会执行文件打开操作。 */
static void log_line(const char *message) {
    WCHAR path[1024];
    DWORD length=0,written=0;
    HANDLE file;
    if(enable_log) moduleblock_flush_stats();
    if(!enable_log || !sibling_path(path,1024,L".log")) return;
    while(message[length]) ++length;
    file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ,0,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,0);
    if(file==INVALID_HANDLE_VALUE) return;
    WriteFile(file,message,length,&written,0);
    WriteFile(file,"\r\n",2,&written,0);
    CloseHandle(file);
}

#include "moduleblock.h"

/* 逐字节验证目标代码，避免将其他游戏版本当成已支持版本。 */
static int matches(const Byte *actual,const Byte *expected,DWORD length) {
    DWORD index;
    for(index=0;index<length;++index) if(actual[index]!=expected[index]) return 0;
    return 1;
}

/* 写入补丁后刷新指令缓存，并恢复目标内存原来的保护属性。 */
static int write_patch(Byte *address,const Byte *replacement,DWORD length,const char *success_message) {
    DWORD previous=0,ignored=0,index;
    if(!VirtualProtect(address,length,PAGE_EXECUTE_READWRITE,&previous)) {
        log_line("[失败] 无法临时修改目标代码页保护属性。");
        return 0;
    }
    for(index=0;index<length;++index) address[index]=replacement[index];
    FlushInstructionCache(GetCurrentProcess(),address,length);
    if(!VirtualProtect(address,length,previous,&ignored)) log_line("[警告] 无法恢复目标代码页保护属性。");
    log_line(success_message);
    return 1;
}

/* 从 PE 映像头读取 SizeOfImage，防止补丁落到其他版本的模块。 */
static DWORD image_size(Byte *module) {
    DWORD pe_offset;
    Byte *pe;
    if(!module || *(unsigned short *)module!=0x5a4d) return 0;
    pe_offset=*(DWORD *)(module+0x3c);
    pe=module+pe_offset;
    if(*(DWORD *)pe!=0x00004550) return 0;
    return *(DWORD *)(pe+24+56);
}

/* DATA.MIX 文件检查回调只在路径等于 data.mix 时写入专用全局标志。
 * 本补丁仅跳过该标志写入，回调仍返回原值，其他文件校验保持原样。
 */
static void install_data_mix_bypass(Byte *exe) {
    static const Byte signature[]={
        0x8b,0x4c,0x24,0x04,0x68,0xc0,0x40,0x02,0x01,
        0xff,0x15,0x4c,0xd1,0xdc,0x00,0x85,0xc0,0x0f,0x94,0xc0,
        0x08,0x05,0x10,0x2b,0x02,0x01,0xb0,0x01,0xc3
    };
    static const Byte nops[]={0x90,0x90,0x90,0x90,0x90,0x90};
    Byte *site;
    if(!ignore_data_mix_modified) {
        log_line("[配置] IgnoreDataMixModified=0，保留原版 DATA.MIX 修改检测。");
        return;
    }
    if(!exe || (DWORD)exe!=0x00400000UL || image_size(exe)!=0x01086000UL) {
        log_line("[失败] WRC3.exe 映像基址或大小不匹配，未修改文件检测逻辑。");
        return;
    }
    if(!matches(exe+0x3820,signature,sizeof(signature))) {
        site=exe+0x3834;
        if(matches(site,nops,sizeof(nops))) log_line("[提示] DATA.MIX 修改标志写入位置已经被其他补丁屏蔽。");
        else log_line("[失败] DATA.MIX 修改检测签名不匹配，未安装补丁。");
        return;
    }
    write_patch(exe+0x3834,nops,sizeof(nops),"[成功] 已屏蔽 DATA.MIX 修改标志写入；其他文件检查保持原样。");
}

/* 解除启动器宽高上限和宽高比过滤，保留系统枚举及 640x480 最低限制。 */
static int patch_resolution(Byte *launcher) {
    static const Byte signature[]={
        0xc6,0x45,0xf2,0x01,0x81,0xf9,0x80,0x07,0x00,0x00,
        0x77,0x0b,0xc6,0x45,0xf3,0x00,0x3d,0xb0,0x04,0x00,
        0x00,0x76,0x04,0xc6,0x45,0xf3,0x01,0x81,0xf9,0x80,
        0x02,0x00,0x00,0x72,0x0b,0x3d,0xe0,0x01,0x00,0x00,
        0x72,0x04,0x32,0xdb
    };
    Byte *patch;
    DWORD previous=0,ignored=0;
    if(!unlock_resolution) {
        log_line("[配置] UnlockResolution=0，不修改启动器分辨率列表。");
        return 1;
    }
    patch=launcher+0x198b9;
    if(!matches(patch,signature,sizeof(signature))) {
        log_line("[失败] 启动器分辨率过滤签名不匹配，未安装补丁。");
        return 0;
    }
    if(!VirtualProtect(patch,0x40,PAGE_EXECUTE_READWRITE,&previous)) {
        log_line("[失败] 无法修改启动器分辨率过滤代码页。");
        return 0;
    }
    /* 清除宽高比拒绝标志，并把 1920、1200 两个最大值替换为 UINT32_MAX。 */
    patch[0]=0x90; patch[1]=0x90; patch[2]=0x90; patch[3]=0x90;
    patch[6]=0xff; patch[7]=0xff; patch[8]=0xff; patch[9]=0xff;
    patch[17]=0xff; patch[18]=0xff; patch[19]=0xff; patch[20]=0xff;
    FlushInstructionCache(GetCurrentProcess(),patch,0x2b);
    if(!VirtualProtect(patch,0x40,previous,&ignored)) log_line("[警告] 无法恢复启动器代码页保护属性。");
    log_line("[成功] 已解除 1920x1200 上限及宽高比过滤；保留系统原生模式枚举和 640x480 最低限制。");
    return 1;
}

/* 启动器调用期间临时使用 DPI 不感知上下文，返回后恢复原线程状态。 */
static int __cdecl show_configuration_hook(int mode,void *settings) {
    HMODULE user32=GetModuleHandleW(L"user32.dll");
    SetDpiFn set_dpi=user32?(SetDpiFn)GetProcAddress(user32,"SetThreadDpiAwarenessContext"):0;
    HANDLE previous=0;
    int result;
    if(fix_dpi && set_dpi) {
        previous=set_dpi((HANDLE)-1);
        if(previous) log_line("[成功] 启动器线程已临时切换为 DPI 不感知模式。");
        else log_line("[警告] 无法切换启动器线程 DPI 模式。");
    } else if(fix_dpi) log_line("[警告] 当前系统未提供 SetThreadDpiAwarenessContext。");
    result=original_show(mode,settings);
    if(previous) {
        if(set_dpi(previous)) log_line("[成功] 已恢复启动器调用前的线程 DPI 模式。");
        else log_line("[警告] 恢复启动器线程 DPI 模式失败。");
    }
    return result;
}

/* 验证启动器模块、导出函数和 EXE 导入槽后再安装 DPI Hook。 */
static void install_launcher(Byte *exe) {
    Byte *launcher=(Byte *)GetModuleHandleW(L"LauncherDialogDLL.dll");
    ShowDialogFn *slot;
    DWORD previous=0,ignored=0;
    if(!launcher || image_size(launcher)!=0x00e99000UL) {
        log_line("[失败] 未找到受支持的 LauncherDialogDLL.dll。");
        return;
    }
    if(unlock_resolution) patch_resolution(launcher);
    if(!fix_dpi) {
        log_line("[配置] FixDPI=0，不接管启动器调用。");
        return;
    }
    original_show=(ShowDialogFn)GetProcAddress(launcher,"ShowConfigurationDialog");
    if(!original_show || (Byte *)original_show!=launcher+0xe9b0) {
        log_line("[失败] ShowConfigurationDialog 导出地址不匹配。");
        return;
    }
    slot=(ShowDialogFn *)(exe+0x9ce904);
    if(*slot!=original_show) {
        log_line("[失败] 启动器导入槽不匹配或已被其他插件接管。");
        return;
    }
    if(!VirtualProtect(slot,sizeof(*slot),PAGE_READWRITE,&previous)) {
        log_line("[失败] 无法修改启动器导入槽保护属性。");
        return;
    }
    *slot=show_configuration_hook;
    if(!VirtualProtect(slot,sizeof(*slot),previous,&ignored)) log_line("[警告] 无法恢复启动器导入槽保护属性。");
    log_line("[成功] 已接管 ShowConfigurationDialog；DPI 修复只在启动器调用期间生效。");
}

/* FNV-1a 指纹用于确认 BML 缓冲区与已分析的原版资源完全一致。 */
static DWORD bml_hash(const Byte *data,DWORD size) {
    DWORD index,hash=2166136261u;
    for(index=0;index<size;++index) hash=(hash^data[index])*16777619u;
    return hash;
}

/* 在保留原字符串字段容量的前提下替换 UTF-16LE ASCII 字符串。
 * 目标字符串只能缩短；余下空间填充 NUL，BML 结构偏移及资源总长度不变。
 */
static int apply_bml_string_edits(Byte *data,DWORD size,DWORD original_hash,DWORD patched_hash,
                                  const BmlStringEdit *edits,DWORD edit_count) {
    HANDLE heap;
    Byte *scratch;
    DWORD index,j,old_length,new_length,capacity;
    DWORD hash;
    if(!data) return 0;
    hash=bml_hash(data,size);
    if(hash==patched_hash) return 2;
    if(hash!=original_hash) return 0;
    heap=GetProcessHeap();
    if(!heap) return -1;
    scratch=(Byte *)HeapAlloc(heap,0,size);
    if(!scratch) return -1;
    for(index=0;index<size;++index) scratch[index]=data[index];
    for(index=0;index<edit_count;++index) {
        const BmlStringEdit *edit=&edits[index];
        old_length=0; new_length=0;
        while(edit->expected[old_length]) ++old_length;
        while(edit->replacement[new_length]) ++new_length;
        if(edit->offset<4 || edit->offset>size || edit->capacity>size-edit->offset ||
           new_length>old_length || old_length*2u+2u>edit->capacity ||
           new_length*2u+2u>edit->capacity) {
            HeapFree(heap,0,scratch); return -1;
        }
        capacity=*(DWORD *)(scratch+edit->offset-4);
        if(capacity!=edit->capacity) { HeapFree(heap,0,scratch); return -1; }
        for(j=0;j<old_length;++j) {
            if(scratch[edit->offset+j*2u]!=(Byte)edit->expected[j] ||
               scratch[edit->offset+j*2u+1u]!=0) {
                HeapFree(heap,0,scratch); return -1;
            }
        }
        if(scratch[edit->offset+old_length*2u]!=0 ||
           scratch[edit->offset+old_length*2u+1u]!=0) {
            HeapFree(heap,0,scratch); return -1;
        }
        for(j=old_length*2u+2u;j<capacity;++j) {
            if(scratch[edit->offset+j]!=0) { HeapFree(heap,0,scratch); return -1; }
        }
        for(j=0;j<capacity;++j) scratch[edit->offset+j]=0;
        for(j=0;j<new_length;++j) scratch[edit->offset+j*2u]=(Byte)edit->replacement[j];
    }
    if(bml_hash(scratch,size)!=patched_hash) { HeapFree(heap,0,scratch); return -1; }
    for(index=0;index<size;++index) data[index]=scratch[index];
    HeapFree(heap,0,scratch);
    return 1;
}

/* 在 BML 节点构建前检查资源指纹。只修改 INITPHASE 和 MAINMENU 两个目标。 */
static int intro_mismatch_logged;
static int online_mismatch_logged;
static int intro_success_logged;
static int online_success_logged;

static void __fastcall build_bml_hook(void *object,void *unused_edx) {
    if(object) {
        Byte *data=*(Byte **)((Byte *)object+0x211c);
        DWORD size=*(DWORD *)((Byte *)object+0x2120);
        if(skip_intro && size==WRC3_INTRO_BML_SIZE) {
            int result=apply_bml_string_edits(data,size,WRC3_INTRO_BML_HASH,WRC3_INTRO_BML_PATCHED_HASH,
                wrc3_intro_edits,sizeof(wrc3_intro_edits)/sizeof(wrc3_intro_edits[0]));
            if(result==1 && !intro_success_logged) {
                log_line("[成功] INITPHASE.BML 已修改：跳过 Milestone、DBox 和 Intro 三段视频；保留初始化、版权页及自动存档提示（均缩短至 1ms）。");
                intro_success_logged=1;
            } else if(result==2 && !intro_success_logged) {
                log_line("[提示] INITPHASE.BML 已处于片头跳过状态。");
                intro_success_logged=1;
            } else if(result==0 && !intro_mismatch_logged) {
                log_line("[诊断] INITPHASE.BML 长度匹配但内容指纹不匹配，未修改。");
                intro_mismatch_logged=1;
            } else if(result<0 && !intro_mismatch_logged) {
                log_line("[失败] INITPHASE.BML 字符串字段校验或临时内存分配失败，保留原版。");
                intro_mismatch_logged=1;
            }
        }
        if(skip_online && size==WRC3_ONLINE_BML_SIZE) {
            int result=apply_bml_string_edits(data,size,WRC3_ONLINE_BML_HASH,WRC3_ONLINE_BML_PATCHED_HASH,
                wrc3_online_edits,sizeof(wrc3_online_edits)/sizeof(wrc3_online_edits[0]));
            if(result==1 && !online_success_logged) {
                log_line("[成功] MAINMENU.BML 已修改：跳过启动时自动邀请检查；保留本地菜单及手动在线入口。");
                online_success_logged=1;
            } else if(result==2 && !online_success_logged) {
                log_line("[提示] MAINMENU.BML 已处于启动离线检查跳过状态。");
                online_success_logged=1;
            } else if(result==0 && !online_mismatch_logged) {
                log_line("[诊断] MAINMENU.BML 长度匹配但内容指纹不匹配，未修改。");
                online_mismatch_logged=1;
            } else if(result<0 && !online_mismatch_logged) {
                log_line("[失败] MAINMENU.BML 字符串字段校验或临时内存分配失败，保留原版。");
                online_mismatch_logged=1;
            }
        }
    }
    /* 不论资源是否命中，都必须执行原生 BML 节点构建。 */
    original_build_bml(object,unused_edx);
}

/* 接管实际文件读取后的 BML 节点构建调用；保留原调用约定和返回地址。 */
static void install_bml_hook(Byte *exe) {
    static const Byte context[]={
        0x8b,0x87,0x20,0x21,0x00,0x00,0x8b,0x8f,0x1c,0x21,0x00,0x00,
        0x8b,0x16,0x8b,0x52,0x60,0x83,0xc4,0x0c,0x6a,0x01,0x50,0x51,
        0x8b,0xce,0xff,0xd2,0x8b,0xcf,0xe8,0x54,0xd4,0xff,0xff,
        0x8b,0x06,0x8b,0x50,0x04
    };
    static const Byte entry[]={
        0x56,0x8b,0xf1,0x8b,0x86,0x1c,0x21,0x00,0x00,0x8b,0x48,0x08,
        0x57,0x8d,0x78,0x0c
    };
    static const Byte call[]={0xe8,0x54,0xd4,0xff,0xff};
    Byte *site=exe+0x7d0947;
    DWORD previous=0,ignored=0,relative;
    if(!skip_intro && !skip_online) {
        log_line("[配置] SkipIntro=0 且 SkipOnline=0，不安装 BML 资源钩子。");
        return;
    }
    if(!matches(exe+0x7d0929,context,sizeof(context)) ||
       !matches(exe+0x7cdda0,entry,sizeof(entry)) || !matches(site,call,sizeof(call))) {
        log_line("[失败] BML 节点构建调用签名不匹配，未安装片头及联网钩子。");
        return;
    }
    original_build_bml=(BuildBmlFn)(exe+0x7cdda0);
    if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&previous)) {
        log_line("[失败] 无法修改 BML 节点构建调用页。");
        return;
    }
    relative=(DWORD)(unsigned long)build_bml_hook-(DWORD)(unsigned long)(site+5);
    site[1]=(Byte)relative; site[2]=(Byte)(relative>>8); site[3]=(Byte)(relative>>16); site[4]=(Byte)(relative>>24);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    if(!VirtualProtect(site,5,previous,&ignored)) log_line("[警告] 无法恢复 BML 调用页保护属性。");
    log_line("[成功] 已接管 BML 节点构建前的读取路径，等待 INITPHASE.BML 和 MAINMENU.BML。");
}

/* DLL_PROCESS_ATTACH 阶段只安装固定签名补丁，不创建线程或修改游戏文件。 */
BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID reserved) {
    Byte *exe;
    (void)reserved;
    if(reason==DLL_PROCESS_ATTACH) {
        self_module=module;
        read_config();
        reset_log();
        log_line("[启动] WRC3QOL v0.1-test5");
        {
            WCHAR ini_path[1024];
            if(sibling_path(ini_path,1024,L".ini")) moduleblock_read_config(ini_path);
            else log_line("[模块控制] 无法取得同名 INI 路径，DLL 黑名单保持关闭。");
            moduleblock_install();
        }
        log_line(unlock_resolution?"[配置] UnlockResolution=1":"[配置] UnlockResolution=0");
        log_line(fix_dpi?"[配置] FixDPI=1":"[配置] FixDPI=0");
        log_line(ignore_data_mix_modified?"[配置] IgnoreDataMixModified=1":"[配置] IgnoreDataMixModified=0");
        log_line(skip_online?"[配置] SkipOnline=1":"[配置] SkipOnline=0");
        log_line(skip_intro?"[配置] SkipIntro=1":"[配置] SkipIntro=0");
        log_line(enable_log?"[配置] EnableLog=1":"[配置] EnableLog=0");
        exe=(Byte *)GetModuleHandleW(0);
        if(!exe || (DWORD)exe!=0x00400000UL || image_size(exe)!=0x01086000UL) {
            log_line("[失败] 当前 WRC3.exe 不是已分析的 V1.0 SKIDROW NODVD 版本。");
            return TRUE;
        }
        install_data_mix_bypass(exe);
        install_launcher(exe);
        install_bml_hook(exe);
    }
    return TRUE;
}
