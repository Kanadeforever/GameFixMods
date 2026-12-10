/* 通用 DLL 加载黑名单。
 * 配置只接受 DLL 文件名和布尔值；未列出的模块始终保持系统原有加载行为。
 * 直接接管 ntdll!LdrLoadDll 函数入口，覆盖常规加载器调用，不依赖调用方的 IAT。
 * 不卸载已经进入进程的模块，也不尝试处理手动映射等绕过原生加载器的方式。
 */
#ifndef WRC_QOL_MODULEBLOCK_H
#define WRC_QOL_MODULEBLOCK_H

#define MB_MAX_ENTRIES 32
#define MB_NAME_CAP 128
#define MB_SECTION_CAP 8192
#define MB_STATUS_DLL_NOT_FOUND ((int)0xC0000135UL)
#define MB_HOOK_MAX_PATCH 16
#define MB_TRAMPOLINE_SIZE 64
#define MB_MEM_COMMIT 0x1000UL
#define MB_MEM_RESERVE 0x2000UL
#define MB_PAGE_EXECUTE_READ 0x20UL

/* LdrLoadDll 使用的 UNICODE_STRING 布局；Length 和 MaximumLength 的单位是字节。 */
typedef struct MB_UNICODE_STRING {
    unsigned short Length;
    unsigned short MaximumLength;
    WCHAR *Buffer;
} MB_UNICODE_STRING;

typedef int (WINAPI *MB_LdrLoadDllFn)(WCHAR *, DWORD *, MB_UNICODE_STRING *, HANDLE *);
typedef WCHAR (WINAPI *MB_RtlUpcaseUnicodeCharFn)(WCHAR);

/* 加载器入口会跳转到此函数；原始实现由运行时生成的 trampoline 调用。 */
static int WINAPI mb_ldr_load_dll_hook(
    WCHAR *dll_path, DWORD *dll_characteristics,
    MB_UNICODE_STRING *dll_name, HANDLE *dll_handle);

typedef struct MB_ModuleEntry {
    WCHAR name[MB_NAME_CAP];
    int block;
    int preloaded;
    volatile LONG blocked_total;
    volatile LONG blocked_pending;
    volatile LONG summary_started;
} MB_ModuleEntry;

static MB_ModuleEntry mb_entries[MB_MAX_ENTRIES];
static DWORD mb_entry_count;
static MB_LdrLoadDllFn mb_original_ldr_load_dll;
static MB_RtlUpcaseUnicodeCharFn mb_upcase_unicode_char;
static WCHAR mb_section_buffer[MB_SECTION_CAP];
static volatile LONG mb_pending_any;
static volatile LONG mb_flush_lock;

/* 对 Unicode 字符使用 Windows 自身的不变大小写映射；API 不可用时回退 ASCII。 */
static WCHAR mb_upper(WCHAR value) {
    if (mb_upcase_unicode_char) return mb_upcase_unicode_char(value);
    if (value >= (WCHAR)'a' && value <= (WCHAR)'z')
        return (WCHAR)(value - (WCHAR)'a' + (WCHAR)'A');
    return value;
}

static int mb_wide_equal(const WCHAR *left, const WCHAR *right) {
    DWORD index = 0;
    if (!left || !right) return 0;
    while (left[index] && right[index]) {
        if (mb_upper(left[index]) != mb_upper(right[index])) return 0;
        ++index;
    }
    return left[index] == 0 && right[index] == 0;
}

static int mb_wide_equal_n(const WCHAR *left, DWORD left_length, const WCHAR *right) {
    DWORD index = 0;
    if (!left || !right) return 0;
    while (index < left_length && right[index]) {
        if (mb_upper(left[index]) != mb_upper(right[index])) return 0;
        ++index;
    }
    return index == left_length && right[index] == 0;
}

static DWORD mb_wide_length(const WCHAR *value) {
    DWORD length = 0;
    if (!value) return 0;
    while (value[length]) ++length;
    return length;
}

static int mb_is_space(WCHAR value) {
    return value == (WCHAR)' ' || value == (WCHAR)'\t' ||
           value == (WCHAR)'\r' || value == (WCHAR)'\n';
}

/* 黑名单键必须是单独的 .dll 文件名，不能带目录、盘符或通配符。 */
static int mb_valid_dll_name(const WCHAR *name, DWORD length) {
    DWORD index;
    if (!name || length < 5 || length >= MB_NAME_CAP) return 0;
    if (name[length - 4] != (WCHAR)'.' ||
        mb_upper(name[length - 3]) != (WCHAR)'D' ||
        mb_upper(name[length - 2]) != (WCHAR)'L' ||
        mb_upper(name[length - 1]) != (WCHAR)'L') return 0;
    for (index = 0; index < length; ++index) {
        WCHAR c = name[index];
        if (c == (WCHAR)'\\' || c == (WCHAR)'/' || c == (WCHAR)':' ||
            c == (WCHAR)'*' || c == (WCHAR)'?' || c == (WCHAR)'=' ||
            c < 0x20) return 0;
    }
    return 1;
}

static int mb_parse_boolean(const WCHAR *value, DWORD length, int *result) {
    if (!value || !result) return 0;
    if (length == 4 && mb_upper(value[0]) == (WCHAR)'T' &&
        mb_upper(value[1]) == (WCHAR)'R' &&
        mb_upper(value[2]) == (WCHAR)'U' &&
        mb_upper(value[3]) == (WCHAR)'E') {
        *result = 1;
        return 1;
    }
    if (length == 5 && mb_upper(value[0]) == (WCHAR)'F' &&
        mb_upper(value[1]) == (WCHAR)'A' &&
        mb_upper(value[2]) == (WCHAR)'L' &&
        mb_upper(value[3]) == (WCHAR)'S' &&
        mb_upper(value[4]) == (WCHAR)'E') {
        *result = 0;
        return 1;
    }
    if (length == 1 && value[0] == (WCHAR)'1') {
        *result = 1;
        return 1;
    }
    if (length == 1 && value[0] == (WCHAR)'0') {
        *result = 0;
        return 1;
    }
    return 0;
}

/* 把模块名转换成便于现有 UTF-8 日志显示的文本；罕见非 ASCII 字符用 ? 表示。 */
static void mb_log_name(const char *prefix, const WCHAR *name, DWORD length) {
    char message[256];
    DWORD out = 0, index = 0;
    while (prefix[index] && out < sizeof(message) - 1)
        message[out++] = prefix[index++];
    for (index = 0; index < length && out < sizeof(message) - 1; ++index) {
        WCHAR c = name[index];
        message[out++] = c <= 0x7f ? (char)c : '?';
    }
    message[out] = 0;
    log_line(message);
}

static int mb_find_entry(const WCHAR *name) {
    DWORD index;
    for (index = 0; index < mb_entry_count; ++index) {
        if (mb_wide_equal(mb_entries[index].name, name)) return (int)index;
    }
    return -1;
}

/* 将无符号整数追加到固定缓冲区，不调用 CRT 格式化函数。 */
static void mb_append_number(char *buffer, DWORD capacity, DWORD *position, DWORD value) {
    char digits[16];
    DWORD count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && count < sizeof(digits));
    while (count && *position + 1 < capacity)
        buffer[(*position)++] = digits[--count];
}

/* 汇总某个 DLL 自上次输出以来被拒绝的请求数量。 */
static void mb_log_block_summary(const WCHAR *name, DWORD length, DWORD pending, DWORD total) {
    char message[256];
    static const char prefix[] = "[模块控制] 已阻止加载：";
    DWORD out = 0, index = 0;
    while (prefix[out] && out + 1 < sizeof(message)) {
        message[out] = prefix[out];
        ++out;
    }
    for (index = 0; index < length && out + 1 < sizeof(message); ++index) {
        WCHAR value = name[index];
        message[out++] = value <= 0x7f ? (char)value : '?';
    }
    {
        static const char middle[] = "；累计请求 ";
        for (index = 0; middle[index] && out + 1 < sizeof(message); ++index)
            message[out++] = middle[index];
    }
    mb_append_number(message, sizeof(message), &out, total);
    {
        static const char middle[] = " 次，本次合并新增 ";
        for (index = 0; middle[index] && out + 1 < sizeof(message); ++index)
            message[out++] = middle[index];
    }
    mb_append_number(message, sizeof(message), &out, pending);
    {
        static const char ending[] = " 次。";
        for (index = 0; ending[index] && out + 1 < sizeof(message); ++index)
            message[out++] = ending[index];
    }
    message[out] = 0;
    log_line(message);
}

/* 在常规日志点汇总计数；通过原子交换避免并发加载请求丢失。 */
static void moduleblock_flush_stats(void) {
    DWORD index;
    if (InterlockedCompareExchange(&mb_pending_any, 0, 0) == 0) return;
    if (InterlockedExchange(&mb_flush_lock, 1) != 0) return;
    InterlockedExchange(&mb_pending_any, 0);
    for (index = 0; index < mb_entry_count; ++index) {
        MB_ModuleEntry *item = &mb_entries[index];
        LONG pending = InterlockedExchange(&item->blocked_pending, 0);
        if (pending > 0) {
            LONG total = InterlockedCompareExchange(&item->blocked_total, 0, 0);
            mb_log_block_summary(item->name, mb_wide_length(item->name),
                                 (DWORD)pending, (DWORD)total);
        }
    }
    InterlockedExchange(&mb_flush_lock, 0);
}

/* 从同名 INI 的 ModuleBlockList 多字符串节读取任意数量的键值。 */
static void moduleblock_read_config(const WCHAR *ini_path) {
    DWORD copied, position = 0;
    mb_entry_count = 0;
    if (!ini_path) {
        log_line("[模块控制] 无法取得 INI 路径，DLL 黑名单保持关闭。");
        return;
    }

    if (!mb_upcase_unicode_char) {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (ntdll) mb_upcase_unicode_char = (MB_RtlUpcaseUnicodeCharFn)
            GetProcAddress(ntdll, "RtlUpcaseUnicodeChar");
    }

    mb_section_buffer[0] = 0;
    mb_section_buffer[1] = 0;
    copied = GetPrivateProfileSectionW(
        L"ModuleBlockList", mb_section_buffer, MB_SECTION_CAP, ini_path);
    if (!copied) {
        log_line("[模块控制] INI 未配置 ModuleBlockList，所有 DLL 按原样加载。");
        return;
    }
    if (copied >= MB_SECTION_CAP - 2)
        log_line("[模块控制] 警告：黑名单配置节达到缓冲区上限，后续条目可能未读取。");

    while (position < copied && mb_section_buffer[position]) {
        WCHAR *entry = mb_section_buffer + position;
        DWORD entry_length = 0, equal_at = 0;
        DWORD key_start, key_end, value_start, value_end, index;
        WCHAR key[MB_NAME_CAP];
        int block_value, existing;

        while (position + entry_length < copied && entry[entry_length])
            ++entry_length;
        position += entry_length + 1;
        if (!entry_length) continue;

        while (equal_at < entry_length && entry[equal_at] != (WCHAR)'=')
            ++equal_at;
        if (equal_at == entry_length) {
            log_line("[模块控制] 忽略无等号的配置项。");
            continue;
        }

        key_start = 0;
        key_end = equal_at;
        while (key_start < key_end && mb_is_space(entry[key_start])) ++key_start;
        while (key_end > key_start && mb_is_space(entry[key_end - 1])) --key_end;
        value_start = equal_at + 1;
        value_end = entry_length;
        while (value_start < value_end && mb_is_space(entry[value_start])) ++value_start;
        while (value_end > value_start && mb_is_space(entry[value_end - 1])) --value_end;

        if (key_end <= key_start || key_end - key_start >= MB_NAME_CAP ||
            !mb_valid_dll_name(entry + key_start, key_end - key_start) ||
            !mb_parse_boolean(entry + value_start, value_end - value_start, &block_value)) {
            log_line("[模块控制] 忽略无效配置项；只接受 DLL 文件名=true/false。");
            continue;
        }

        for (index = 0; index < key_end - key_start; ++index)
            key[index] = entry[key_start + index];
        key[index] = 0;

        existing = mb_find_entry(key);
        if (existing >= 0) {
            mb_entries[existing].block = block_value;
            mb_entries[existing].preloaded = 0;
        } else {
            if (mb_entry_count >= MB_MAX_ENTRIES) {
                log_line("[模块控制] 已达到 32 个 DLL 条目的上限，忽略后续项目。");
                continue;
            }
            for (index = 0; index <= key_end - key_start; ++index)
                mb_entries[mb_entry_count].name[index] = key[index];
            mb_entries[mb_entry_count].block = block_value;
            mb_entries[mb_entry_count].preloaded = 0;
            ++mb_entry_count;
        }
    }

    log_line("[模块控制] 已读取 ModuleBlockList 配置节。");
    {
        DWORD index;
        for (index = 0; index < mb_entry_count; ++index) {
            MB_ModuleEntry *item = &mb_entries[index];
            DWORD length = mb_wide_length(item->name);
            mb_log_name(item->block ? "[模块控制] 配置为禁止：" :
                                      "[模块控制] 配置为允许：",
                        item->name, length);
            if (item->block && GetModuleHandleW(item->name)) {
                item->preloaded = 1;
                mb_log_name("[模块控制] 模块已在插件初始化前加载，不会强制卸载：",
                            item->name, length);
            }
        }
    }
}

/* 判断一个字节是否为 x86 指令前缀，并记录影响操作数或地址长度的前缀。 */
static int mb_is_prefix(Byte value, int *operand16, int *address16) {
    switch (value) {
    case 0xF0: case 0xF2: case 0xF3:
    case 0x2E: case 0x36: case 0x3E: case 0x26: case 0x64: case 0x65:
        return 1;
    case 0x66: *operand16 = 1; return 1;
    case 0x67: *address16 = 1; return 1;
    default: return 0;
    }
}

/* 解码常见 x86 指令长度。遇到相对分支或不认识的指令时由上层拒绝安装，
 * 避免复制到 trampoline 后改变原始相对寻址语义。
 */
static DWORD mb_decode_x86_instruction(const Byte *code, int *relative) {
    DWORD p = 0, immediate = 0, displacement = 0;
    int operand16 = 0, address16 = 0, has_modrm = 0, is_relative = 0;
    Byte opcode, second = 0, modrm = 0;
    DWORD mod, reg, rm;

    if (!code || !relative) return 0;
    *relative = 0;
    while (p < 15 && mb_is_prefix(code[p], &operand16, &address16)) ++p;
    if (p >= 15) return 0;
    opcode = code[p++];

    /* 32 位模式下 C4/C5/62 可能是 VEX/EVEX 前缀；本解码器不重定位这些指令。 */
    if ((opcode == 0xC4 || opcode == 0xC5 || opcode == 0x62) &&
        p < 15 && (code[p] & 0xC0) == 0xC0)
        return 0;

    if (opcode == 0x0F) {
        if (p >= 15) return 0;
        second = code[p++];
        if (second == 0x38 || second == 0x3A) {
            if (p >= 15) return 0;
            ++p;                 /* 第三个操作码字节 */
            has_modrm = 1;
            if (second == 0x3A) immediate = 1;
        } else if (second >= 0x80 && second <= 0x8F) {
            is_relative = 1;
            immediate = operand16 ? 2 : 4;
        } else {
            switch (second) {
            case 0x05: case 0x06: case 0x07: case 0x08: case 0x09:
            case 0x0B: case 0x0E: case 0x30: case 0x31: case 0x32:
            case 0x33: case 0x34: case 0x35: case 0x37: case 0x77:
            case 0xA0: case 0xA1: case 0xA2: case 0xA8: case 0xA9: case 0xAA:
                has_modrm = 0;
                break;
            case 0xC8: case 0xC9: case 0xCA: case 0xCB:
            case 0xCC: case 0xCD: case 0xCE: case 0xCF:
                has_modrm = 0;
                break;
            default:
                has_modrm = 1;
                break;
            }
            if (second == 0x0F ||
                (second >= 0x70 && second <= 0x73) ||
                second == 0xA4 || second == 0xAC || second == 0xBA ||
                second == 0xC2 || second == 0xC4 || second == 0xC5 ||
                second == 0xC6)
                immediate = 1;
        }
    } else {
        if ((opcode <= 0x03) || (opcode >= 0x08 && opcode <= 0x0B) ||
            (opcode >= 0x10 && opcode <= 0x13) || (opcode >= 0x18 && opcode <= 0x1B) ||
            (opcode >= 0x20 && opcode <= 0x23) || (opcode >= 0x28 && opcode <= 0x2B) ||
            (opcode >= 0x30 && opcode <= 0x33) || (opcode >= 0x38 && opcode <= 0x3B) ||
            opcode == 0x62 || opcode == 0x63 || opcode == 0x69 || opcode == 0x6B ||
            (opcode >= 0x80 && opcode <= 0x8F) ||
            opcode == 0xC0 || opcode == 0xC1 || opcode == 0xC4 || opcode == 0xC5 ||
            opcode == 0xC6 || opcode == 0xC7 ||
            (opcode >= 0xD0 && opcode <= 0xD3) ||
            (opcode >= 0xD8 && opcode <= 0xDF) ||
            opcode == 0xF6 || opcode == 0xF7 || opcode == 0xFE || opcode == 0xFF)
            has_modrm = 1;

        if ((opcode & 0x07) == 0x04 && opcode <= 0x3F) immediate = 1;
        if ((opcode & 0x07) == 0x05 && opcode <= 0x3F) immediate = operand16 ? 2 : 4;
        if (opcode == 0x68 || opcode == 0x69 || opcode == 0x81 ||
            opcode == 0xA9 || (opcode >= 0xB8 && opcode <= 0xBF) || opcode == 0xC7)
            immediate = operand16 ? 2 : 4;
        if (opcode == 0x6A || opcode == 0x6B || opcode == 0x80 ||
            opcode == 0x82 || opcode == 0x83 || opcode == 0xA8 ||
            (opcode >= 0xB0 && opcode <= 0xB7) || opcode == 0xC0 ||
            opcode == 0xC1 || opcode == 0xC6 || opcode == 0xCD ||
            opcode == 0xD4 || opcode == 0xD5 ||
            (opcode >= 0xE4 && opcode <= 0xE7)) immediate = 1;
        if (opcode >= 0x70 && opcode <= 0x7F) { immediate = 1; is_relative = 1; }
        if (opcode >= 0xE0 && opcode <= 0xE3) { immediate = 1; is_relative = 1; }
        if (opcode == 0xE8 || opcode == 0xE9) { immediate = operand16 ? 2 : 4; is_relative = 1; }
        if (opcode == 0xEB) { immediate = 1; is_relative = 1; }
        if (opcode == 0xC2 || opcode == 0xCA) immediate = 2;
        if (opcode == 0xC8) immediate = 3;
        if (opcode == 0x9A || opcode == 0xEA) immediate = (operand16 ? 2 : 4) + 2;
        if (opcode >= 0xA0 && opcode <= 0xA3) immediate = address16 ? 2 : 4;

        /* 0xF6/0xF7 只有 /0、/1 组带立即数，其余组没有。 */
    }

    if (has_modrm) {
        if (p >= 15) return 0;
        modrm = code[p++];
        mod = modrm >> 6;
        reg = (modrm >> 3) & 7;
        rm = modrm & 7;
        if (address16) {
            if (mod == 0 && rm == 6) displacement = 2;
            else if (mod == 1) displacement = 1;
            else if (mod == 2) displacement = 2;
        } else {
            if (mod != 3 && rm == 4) {
                Byte sib;
                if (p >= 15) return 0;
                sib = code[p++];
                if (mod == 0 && (sib & 7) == 5) displacement = 4;
            }
            if (mod == 0 && rm == 5) displacement = 4;
            else if (mod == 1) displacement = 1;
            else if (mod == 2) displacement = 4;
        }
        if (opcode == 0xF6 && reg <= 1) immediate = 1;
        if (opcode == 0xF7 && reg <= 1) immediate = operand16 ? 2 : 4;
    }

    p += displacement + immediate;
    if (p == 0 || p > 15) return 0;
    *relative = is_relative;
    return p;
}

/* 为原函数生成 trampoline。相对分支不做重定位，遇到时安全拒绝安装。 */
static int moduleblock_build_trampoline(
    const Byte *target, DWORD target_address, Byte *trampoline,
    DWORD trampoline_address, DWORD *patch_length) {
    DWORD copied = 0, index;
    if (!target || !trampoline || !patch_length) return 0;
    while (copied < 5) {
        int relative = 0;
        DWORD length = mb_decode_x86_instruction(target + copied, &relative);
        if (!length || relative || copied + length > MB_HOOK_MAX_PATCH) return 0;
        copied += length;
    }
    for (index = 0; index < copied; ++index) trampoline[index] = target[index];
    trampoline[copied] = 0xE9;
    *(DWORD *)(trampoline + copied + 1) =
        (target_address + copied) - (trampoline_address + copied + 5);
    *patch_length = copied;
    return 1;
}

/* CET/IBT 启用时，函数入口的 ENDBR32 必须保留；trampoline 也需要以 ENDBR32 开头，
 * 这样原函数指针仍可通过间接调用安全进入 trampoline。
 */
static int moduleblock_prepare_trampoline(
    const Byte *target, DWORD target_address, Byte *trampoline,
    DWORD trampoline_address, DWORD *patch_length, DWORD *prefix_length) {
    DWORD prefix = 0, index;
    if (!target || !trampoline || !patch_length || !prefix_length) return 0;
    if (target[0] == 0xF3 && target[1] == 0x0F &&
        target[2] == 0x1E && target[3] == 0xFB) {
        prefix = 4;
        for (index = 0; index < prefix; ++index) trampoline[index] = target[index];
    }
    if (!moduleblock_build_trampoline(
            target + prefix, target_address + prefix,
            trampoline + prefix, trampoline_address + prefix, patch_length))
        return 0;
    *prefix_length = prefix;
    return 1;
}

/* 输出 ntdll 函数入口字节，便于识别系统版本差异或其他插件预先安装的 Hook。 */
static void moduleblock_log_entry_bytes(const Byte *address) {
    static const char digits[] = "0123456789ABCDEF";
    char message[128] = "[模块控制] LdrLoadDll 入口字节：";
    DWORD out = 0, index;
    while (message[out]) ++out;
    for (index = 0; index < 16 && out + 4 < sizeof(message); ++index) {
        Byte value = address[index];
        message[out++] = digits[value >> 4];
        message[out++] = digits[value & 15];
        message[out++] = ' ';
    }
    message[out] = 0;
    log_line(message);
    if (address[0] == 0xE9) {
        static const char digits[] = "0123456789ABCDEF";
        DWORD displacement = (DWORD)address[1] | ((DWORD)address[2] << 8) |
                              ((DWORD)address[3] << 16) | ((DWORD)address[4] << 24);
        DWORD destination = (DWORD)(unsigned long)(address + 5) + displacement;
        char target_message[] = "[模块控制] 入口 E9 相对跳转目标：0x00000000；现有跳转保持不变。";
        DWORD start = 0, value;
        while (target_message[start] && !(target_message[start] == '0' && target_message[start + 1] == 'x')) ++start;
        start += 2;
        for (value = 0; value < 8; ++value)
            target_message[start + value] = digits[(destination >> ((7 - value) * 4)) & 0x0f];
        log_line(target_message);
    }
}

/* 阻止匹配模块的常规加载请求；其他请求通过 trampoline 执行原生加载器。 */
static int WINAPI mb_ldr_load_dll_hook(
    WCHAR *dll_path, DWORD *dll_characteristics,
    MB_UNICODE_STRING *dll_name, HANDLE *dll_handle) {
    DWORD character_count, basename_start = 0, index;
    if (dll_name && dll_name->Buffer && dll_name->Length >= sizeof(WCHAR)) {
        character_count = dll_name->Length / sizeof(WCHAR);
        for (index = 0; index < character_count; ++index) {
            if (dll_name->Buffer[index] == (WCHAR)'\\' ||
                dll_name->Buffer[index] == (WCHAR)'/')
                basename_start = index + 1;
        }
        if (basename_start < character_count) {
            DWORD basename_length = character_count - basename_start;
            for (index = 0; index < mb_entry_count; ++index) {
                MB_ModuleEntry *item = &mb_entries[index];
                if (item->block && !item->preloaded &&
                    mb_wide_equal_n(dll_name->Buffer + basename_start,
                                    basename_length, item->name)) {
                    InterlockedIncrement(&item->blocked_total);
                    InterlockedIncrement(&item->blocked_pending);
                    InterlockedIncrement(&mb_pending_any);
                    if (dll_handle) *dll_handle = 0;
                    /* 首次命中立即留下证据；后续重复请求只计数，交给常规日志点汇总。 */
                    if (InterlockedExchange(&item->summary_started, 1) == 0)
                        moduleblock_flush_stats();
                    return MB_STATUS_DLL_NOT_FOUND;
                }
            }
        }
    }
    if (!mb_original_ldr_load_dll) return MB_STATUS_DLL_NOT_FOUND;
    {
        int status = mb_original_ldr_load_dll(
            dll_path, dll_characteristics, dll_name, dll_handle);
        moduleblock_flush_stats();
        return status;
    }
}

/* 在 DllMain 中直接改写 ntdll!LdrLoadDll 入口；所有正常调用者共用该入口，
 * 因此不再依赖 kernel32、kernelbase 或游戏 EXE 是否导入该函数。
 */
static void moduleblock_install(void) {
    HMODULE ntdll;
    Byte *target;
    Byte *patch_target;
    Byte *trampoline;
    DWORD patch_length = 0, prefix_length = 0, previous = 0, ignored = 0;
    DWORD relative;
    DWORD index;
    int has_active_entry = 0;

    for (index = 0; index < mb_entry_count; ++index) {
        if (mb_entries[index].block && !mb_entries[index].preloaded) {
            has_active_entry = 1;
            break;
        }
    }
    if (!mb_entry_count || !has_active_entry) {
        log_line("[模块控制] 没有需要拦截的 DLL，未安装加载钩子。");
        return;
    }

    ntdll = GetModuleHandleW(L"ntdll.dll");
    if (!ntdll) {
        log_line("[模块控制] 无法取得 ntdll.dll，DLL 黑名单未启用。");
        return;
    }
    target = (Byte *)GetProcAddress(ntdll, "LdrLoadDll");
    if (!target) {
        log_line("[模块控制] 无法解析 ntdll!LdrLoadDll，DLL 黑名单未启用。");
        return;
    }

    trampoline = (Byte *)VirtualAlloc(
        0, MB_TRAMPOLINE_SIZE, MB_MEM_COMMIT | MB_MEM_RESERVE,
        PAGE_EXECUTE_READWRITE);
    if (!trampoline) {
        log_line("[模块控制] 无法分配加载器 trampoline，DLL 黑名单未启用。");
        return;
    }
    if (!moduleblock_prepare_trampoline(
            target, (DWORD)(unsigned long)target, trampoline,
            (DWORD)(unsigned long)trampoline, &patch_length, &prefix_length)) {
        moduleblock_log_entry_bytes(target);
        log_line("[模块控制] LdrLoadDll 入口指令无法安全重定位，未修改系统加载器。");
        return;
    }
    patch_target = target + prefix_length;

    /* 先完成 trampoline 并发布原函数指针，再修改入口，避免 Hook 调用时空指针。
     * 如果入口带 ENDBR32，原始标记保留在系统函数和 trampoline 的最前面。
     */
    FlushInstructionCache(GetCurrentProcess(), trampoline, prefix_length + patch_length + 5);
    if (!VirtualProtect(trampoline, MB_TRAMPOLINE_SIZE, MB_PAGE_EXECUTE_READ, &ignored))
        log_line("[模块控制] 警告：无法将 trampoline 改为只读可执行内存。");
    mb_original_ldr_load_dll = (MB_LdrLoadDllFn)(unsigned long)trampoline;

    if (!VirtualProtect(patch_target, patch_length, PAGE_EXECUTE_READWRITE, &previous)) {
        mb_original_ldr_load_dll = 0;
        log_line("[模块控制] 无法修改 ntdll!LdrLoadDll 代码页，DLL 黑名单未启用。");
        return;
    }
    patch_target[0] = 0xE9;
    relative = (DWORD)(unsigned long)mb_ldr_load_dll_hook -
               ((DWORD)(unsigned long)patch_target + 5);
    *(DWORD *)(patch_target + 1) = relative;
    for (index = 5; index < patch_length; ++index) patch_target[index] = 0x90;
    FlushInstructionCache(GetCurrentProcess(), patch_target, patch_length);
    if (!VirtualProtect(patch_target, patch_length, previous, &ignored))
        log_line("[模块控制] 警告：无法恢复 ntdll!LdrLoadDll 原始页保护属性。");

    log_line("[模块控制] 已直接接管 ntdll!LdrLoadDll 函数入口；后续常规 DLL 加载请求均经过黑名单检查。");
}

#endif /* WRC_QOL_MODULEBLOCK_H */
