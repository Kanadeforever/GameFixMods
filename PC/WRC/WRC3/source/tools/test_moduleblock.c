/* 通用 DLL 黑名单的独立测试。
 * 使用模拟 Win32 API，验证配置解析、x86 入口指令解码、trampoline 生成和拦截回调。
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t DWORD;
typedef uint16_t WCHAR;
typedef int32_t LONG;
typedef unsigned char Byte;
typedef int BOOL;
typedef void *HANDLE;
typedef void *HMODULE;
#define WINAPI
#define PAGE_READWRITE 4
#define PAGE_EXECUTE_READWRITE 0x40
#define TRUE 1

static const char *mock_entries[] = {
    "AudioDevProps2.dll=true",
    "NahimicOSD.dll=TRUE",
    "ProductInfo.dll=false",
    "Path\\Outside.dll=true",
    "*.dll=true",
    "Broken.dll=perhaps",
    "audiodevprops2.DLL=false"
};

static int log_calls;
static char last_log[256];
static void log_line(const char *message) {
    ++log_calls;
    strncpy(last_log, message, sizeof(last_log) - 1);
    last_log[sizeof(last_log) - 1] = 0;
}
static LONG WINAPI InterlockedIncrement(volatile LONG *value) { return ++(*value); }
static LONG WINAPI InterlockedExchange(volatile LONG *value, LONG replacement) { LONG old = *value; *value = replacement; return old; }
static LONG WINAPI InterlockedCompareExchange(volatile LONG *value, LONG replacement, LONG comparand) { LONG old = *value; if (old == comparand) *value = replacement; return old; }

static DWORD WINAPI GetPrivateProfileSectionW(
    const WCHAR *section, WCHAR *output, DWORD capacity, const WCHAR *path) {
    DWORD position = 0;
    unsigned int index;
    (void)section;
    (void)path;
    for (index = 0; index < sizeof(mock_entries) / sizeof(mock_entries[0]); ++index) {
        const char *item = mock_entries[index];
        while (*item) {
            if (position + 2 >= capacity) return capacity - 2;
            output[position++] = (WCHAR)(unsigned char)*item++;
        }
        output[position++] = 0;
    }
    output[position] = 0;
    return position - 1;
}

static HMODULE WINAPI GetModuleHandleW(const WCHAR *name) {
    (void)name;
    return 0;
}

static void *WINAPI GetProcAddress(HMODULE module, const char *name) {
    (void)module;
    (void)name;
    return 0;
}

static BOOL WINAPI VirtualProtect(void *address, DWORD size, DWORD protection, DWORD *old) {
    (void)address;
    (void)size;
    (void)protection;
    if (old) *old = PAGE_READWRITE;
    return 1;
}

static void *WINAPI VirtualAlloc(void *address, DWORD size, DWORD type, DWORD protection) {
    (void)address;
    (void)size;
    (void)type;
    (void)protection;
    return 0;
}

static BOOL WINAPI FlushInstructionCache(HANDLE process, const void *address, DWORD size) {
    (void)process;
    (void)address;
    (void)size;
    return 1;
}

static HANDLE WINAPI GetCurrentProcess(void) { return 0; }

#include "../src/moduleblock.h"

static int original_calls;
static int WINAPI original_stub(
    WCHAR *dll_path, DWORD *dll_characteristics,
    MB_UNICODE_STRING *dll_name, HANDLE *dll_handle) {
    (void)dll_path;
    (void)dll_characteristics;
    (void)dll_name;
    ++original_calls;
    if (dll_handle) *dll_handle = (HANDLE)(uintptr_t)0x1234;
    return 0;
}

static void require(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "[失败] %s\n", message);
        exit(1);
    }
}

int main(void) {
    int index;
    int value;
    DWORD patch_length = 0, prefix_length = 0;
    Byte trampoline[MB_TRAMPOLINE_SIZE];
    Byte prologue[] = {0x8B,0xFF,0x55,0x8B,0xEC,0x83,0xEC,0x10,0x90,0x90};
    Byte endbr_prologue[] = {0xF3,0x0F,0x1E,0xFB,0x55,0x8B,0xEC,0x83,0xEC,0x10,0x90};
    Byte branch_prologue[] = {0xE9,0x00,0x00,0x00,0x00,0x90};
    Byte vex_prologue[] = {0xC5,0xF8,0x77,0x55,0x8B,0xEC};
    WCHAR valid_name[] = {'A','u','d','i','o','D','e','v','P','r','o','p','s','2','.','d','l','l',0};
    WCHAR invalid_path[] = {'C',':','\\','x','.','d','l','l',0};
    WCHAR invalid_wildcard[] = {'*','.','d','l','l',0};

    require(mb_valid_dll_name(valid_name, 18), "合法 DLL 文件名应被接受");
    require(!mb_valid_dll_name(invalid_path, 8), "带路径的 DLL 名称必须拒绝");
    require(!mb_valid_dll_name(invalid_wildcard, 5), "通配符必须拒绝");
    require(mb_parse_boolean((const WCHAR[]){'t','R','u','E'}, 4, &value) && value == 1,
            "true 应解析为禁止加载");
    require(mb_parse_boolean((const WCHAR[]){'F','A','L','S','E'}, 5, &value) && value == 0,
            "false 应解析为允许加载");
    require(mb_parse_boolean((const WCHAR[]){'1'}, 1, &value) && value == 1,
            "1 应作为 true 的兼容写法");
    require(mb_parse_boolean((const WCHAR[]){'0'}, 1, &value) && value == 0,
            "0 应作为 false 的兼容写法");
    require(!mb_parse_boolean((const WCHAR[]){'y','e','s'}, 3, &value),
            "不明确的布尔值必须拒绝");

    moduleblock_read_config((const WCHAR[]){'t','e','s','t','.','i','n','i',0});
    moduleblock_install(); /* 模拟系统 API 不可用时必须安全退出，不得修改任何地址。 */
    require(mb_entry_count == 3, "非法路径、通配符和非法布尔值不得进入黑名单");

    index = mb_find_entry((const WCHAR[]){'A','U','D','I','O','D','E','V','P','R','O','P','S','2','.','D','L','L',0});
    require(index >= 0, "文件名匹配必须忽略大小写");
    require(mb_entries[index].block == 0,
            "重复的同名配置应以后出现的值为准");

    index = mb_find_entry((const WCHAR[]){'N','a','h','i','m','i','c','O','S','D','.','d','l','l',0});
    require(index >= 0 && mb_entries[index].block == 1,
            "true 配置应保存为禁止加载");

    index = mb_find_entry((const WCHAR[]){'P','r','o','d','u','c','t','I','n','f','o','.','d','l','l',0});
    require(index >= 0 && mb_entries[index].block == 0,
            "false 配置应保存为允许加载");

    /* 检查常见 Windows x86 函数序言以及 CET ENDBR32 序言。 */
    require(mb_decode_x86_instruction(prologue, &value) == 2 && value == 0,
            "mov edi,edi 应识别为 2 字节非相对指令");
    require(mb_decode_x86_instruction(endbr_prologue, &value) == 4 && value == 0,
            "ENDBR32 应识别为 4 字节非相对指令");

    /* trampoline 必须完整复制指令，再跳回原函数未覆盖的位置。 */
    memset(trampoline, 0, sizeof(trampoline));
    require(moduleblock_build_trampoline(prologue, 0x10000000UL,
                trampoline, 0x20000000UL, &patch_length),
            "标准 x86 序言应能生成 trampoline");
    require(patch_length == 5, "mov edi,edi + push ebp + mov ebp,esp 应覆盖 5 字节");
    require(memcmp(trampoline, prologue, patch_length) == 0,
            "trampoline 开头必须保留原始指令");
    require(trampoline[patch_length] == 0xE9,
            "trampoline 尾部必须使用近跳转返回原函数");

    memset(trampoline, 0, sizeof(trampoline));
    require(moduleblock_prepare_trampoline(endbr_prologue, 0x10000000UL,
                trampoline, 0x20000000UL, &patch_length, &prefix_length),
            "带 ENDBR32 的序言应能生成 trampoline");
    require(prefix_length == 4 && patch_length == 6,
            "系统入口的 ENDBR32 必须保留，Hook 从后续完整指令开始");
    require(memcmp(trampoline, endbr_prologue, 4) == 0,
            "trampoline 必须以原始 ENDBR32 开头");
    require(memcmp(trampoline + 4, endbr_prologue + 4, patch_length) == 0,
            "trampoline 必须复制 ENDBR32 后的完整原始指令");
    require(trampoline[4 + patch_length] == 0xE9,
            "保留 ENDBR32 的 trampoline 仍必须正确跳回原函数");
    require(!moduleblock_build_trampoline(branch_prologue, 0x10000000UL,
                trampoline, 0x20000000UL, &patch_length),
            "入口含相对跳转时必须拒绝安装，避免错误重定位");
    require(mb_decode_x86_instruction(vex_prologue, &value) == 0,
            "解码器不支持的 VEX 指令必须拒绝，而不能猜测长度");

    /* 黑名单请求返回 DLL_NOT_FOUND；明确允许项正常转发原始加载器。 */
    {
        WCHAR blocked_path[] = {
            'C',':','\\','P','r','o','g','r','a','m','D','a','t','a','\\',
            'A','-','V','o','l','u','t','e','\\','N','a','h','i','m','i','c','O','S','D','.','d','l','l'
        };
        WCHAR allowed_name[] = {'P','r','o','d','u','c','t','I','n','f','o','.','d','l','l'};
        MB_UNICODE_STRING request;
        HANDLE result_handle;
        int blocked_index = mb_find_entry((const WCHAR[]){
            'N','a','h','i','m','i','c','O','S','D','.','d','l','l',0
        });
        require(blocked_index >= 0, "测试黑名单应包含 NahimicOSD");
        mb_original_ldr_load_dll = original_stub;
        original_calls = 0;

        request.Length = (unsigned short)sizeof(blocked_path);
        request.MaximumLength = request.Length;
        request.Buffer = blocked_path;
        result_handle = (HANDLE)(uintptr_t)0x5555;
        require(mb_ldr_load_dll_hook(0, 0, &request, &result_handle) ==
                MB_STATUS_DLL_NOT_FOUND,
                "命中黑名单的完整路径应返回 STATUS_DLL_NOT_FOUND");
        require(result_handle == 0, "被阻止时输出模块句柄必须清零");
        require(original_calls == 0, "被阻止时不得调用原生加载函数");

        request.Length = (unsigned short)sizeof(allowed_name);
        request.MaximumLength = request.Length;
        request.Buffer = allowed_name;
        result_handle = 0;
        require(mb_ldr_load_dll_hook(0, 0, &request, &result_handle) == 0,
                "false 配置的 DLL 应正常转发");
        require(original_calls == 1 && result_handle == (HANDLE)(uintptr_t)0x1234,
                "允许项应保留原生加载函数的返回值和模块句柄");

        /* 多次拒绝同一 DLL 时只累计计数，汇总时输出一条记录。 */
        log_calls = 0;
        last_log[0] = 0;
        request.Length = (unsigned short)sizeof(blocked_path);
        request.MaximumLength = request.Length;
        request.Buffer = blocked_path;
        require(mb_ldr_load_dll_hook(0, 0, &request, &result_handle) ==
                MB_STATUS_DLL_NOT_FOUND, "再次命中黑名单仍应拒绝加载");
        require(mb_ldr_load_dll_hook(0, 0, &request, &result_handle) ==
                MB_STATUS_DLL_NOT_FOUND, "重复命中黑名单仍应拒绝加载");
        require(log_calls == 0, "重复加载回调不得逐次写日志");
        moduleblock_flush_stats();
        require(log_calls == 1, "重复请求应合并为一条汇总日志");
        require(strstr(last_log, "NahimicOSD.dll") != 0 &&
                strstr(last_log, "累计请求 3 次，本次合并新增 2 次") != 0, "汇总日志应包含准确累计次数和本次新增次数");
        moduleblock_flush_stats();
        require(log_calls == 1, "没有新增请求时不得重复输出汇总日志");
    }

    puts("[通过] 配置解析、大小写匹配、x86 指令解码、trampoline、分支拒绝、DLL 加载拦截及重复日志聚合测试通过。");
    return 0;
}
