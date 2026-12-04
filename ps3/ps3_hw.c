#include "ps3_hw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <errno.h>
#include <limits.h>
#include <reent.h>
#include <sys/lock.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/syslimits.h>

#include <ppu-lv2.h>
#include <lv2/memory.h>
#include <lv2/mutex.h>
#include <lv2/spinlock.h>
#include <sys/memory.h>
#include <lv2/sysfs.h>
#include <sys/mutex.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <sysmodule/sysmodule.h>
#include <sysutil/sysutil.h>
#include <io/pad.h>
#include <audio/audio.h>
#include "zip.h"

SYS_PROCESS_PARAM(1001, 0x100000)
#include "ps3_diag.h"

#define PS3_PAGE_SIZE_1M          (1024ULL * 1024ULL)
#define PS3_PAGE_SIZE_64K         (64ULL * 1024ULL)
#define PS3_DEFAULT_SBRK_SIZE     (136ULL * 1024ULL * 1024ULL)
#define PS3_MIN_SBRK_SIZE         (64ULL * 1024ULL * 1024ULL)
#define PS3_LV2_RESERVE_BYTES     (38ULL * 1024ULL * 1024ULL)

typedef struct {
    u32 total_user_memory;
    u32 available_user_memory;
} ps3_mem_info_t;

static int ps3GetUserMemory(ps3_mem_info_t* info) {
    lv2syscall1(352, (u64)(uintptr_t)info);
    return_to_user_prog(int);
}

static char* g_sbrkBase = NULL;
static char* g_sbrkEnd = NULL;
static char* g_sbrkCur = NULL;
static volatile int g_sbrkSpin = 0;

static void ps3SbrkInitOnce(void) {
    if (g_sbrkBase != NULL) {
        return;
    }
    while (__sync_lock_test_and_set(&g_sbrkSpin, 1)) {
    }
    if (g_sbrkBase == NULL) {
        size_t sbrkSize = (size_t)PS3_DEFAULT_SBRK_SIZE;
        ps3_mem_info_t memInfo __attribute__((aligned(8))) = { 0, 0 };
        if (ps3GetUserMemory(&memInfo) == 0 &&
            memInfo.available_user_memory > (PS3_MIN_SBRK_SIZE + PS3_LV2_RESERVE_BYTES)) {
            size_t candidate = ((size_t)memInfo.available_user_memory - (size_t)PS3_LV2_RESERVE_BYTES) &
                               ~(size_t)(PS3_PAGE_SIZE_1M - 1ULL);
            if (candidate < sbrkSize && candidate >= (size_t)PS3_MIN_SBRK_SIZE) {
                sbrkSize = candidate;
            }
        }
        while (sbrkSize >= (size_t)PS3_MIN_SBRK_SIZE) {
            sys_mem_addr_t base = 0;
            s32 ret = sysMemoryAllocate(sbrkSize, SYS_MEMORY_PAGE_SIZE_1M, &base);
            if (ret != 0 || base == 0) {
                size_t size64k = sbrkSize & ~(size_t)(PS3_PAGE_SIZE_64K - 1ULL);
                ret = sysMemoryAllocate(size64k, SYS_MEMORY_PAGE_SIZE_64K, &base);
                if (ret == 0 && base != 0) {
                    sbrkSize = size64k;
                }
            }
            if (ret == 0 && base != 0) {
                g_sbrkBase = (char*)(uintptr_t)base;
                g_sbrkCur = g_sbrkBase;
                g_sbrkEnd = g_sbrkBase + sbrkSize;
                break;
            }
            sbrkSize -= (size_t)(8ULL * PS3_PAGE_SIZE_1M);
        }
    }
    __sync_lock_release(&g_sbrkSpin);
}

caddr_t __librt_sbrk_r(struct _reent* ptr, ptrdiff_t incr) {
    ps3SbrkInitOnce();
    if (g_sbrkBase == NULL) {
        if (ptr) ptr->_errno = ENOMEM;
        return (caddr_t)-1;
    }
    while (__sync_lock_test_and_set(&g_sbrkSpin, 1)) {
    }
    char* prev = g_sbrkCur;
    char* next = g_sbrkCur + incr;
    if (next < g_sbrkBase || next > g_sbrkEnd) {
        static int s_oomLogged = 0;
        __sync_lock_release(&g_sbrkSpin);
        if (s_oomLogged < 8) {
            s_oomLogged++;
            ps3BootTraceFmt("sbrk: OOM incr=%ld used=%lu/%lu",
                            (long)incr,
                            (unsigned long)(g_sbrkCur - g_sbrkBase),
                            (unsigned long)(g_sbrkEnd - g_sbrkBase));
        }
        if (ptr) ptr->_errno = ENOMEM;
        return (caddr_t)-1;
    }
    g_sbrkCur = next;
    __sync_lock_release(&g_sbrkSpin);
    return (caddr_t)prev;
}

static s32 g_lockInitGuard = 0;

void __libc_auto_lock_allocate(sys_lwmutex_t* lwmutex) {
    static const sys_lwmutex_attr_t attr = {
        SYS_LWMUTEX_PROTOCOL_PRIO,
        SYS_LWMUTEX_ATTR_RECURSIVE,
        ""
    };
    if (!lwmutex) {
        return;
    }
    sysSpinlockLock(&g_lockInitGuard);
    if (lwmutex->attribute == 0U) {
        (void)sysLwMutexCreate(lwmutex, &attr);
    }
    sysSpinlockUnlock(&g_lockInitGuard);
}

char __cwd[MAXPATHLEN] = PS3_ROOT_DIR;

static void ps3SimplifyPath(char* p) {
    char* cur = p;
    char c;
    int32_t idx;
    do {
        c = *(cur++);
        if (c == '/' || c == '\0') {
            idx = (int32_t)(cur - p);
            if (idx >= 3 && cur[-2] == '.' && cur[-3] == '/') {
                idx -= 2;
                cur -= 2;
                memmove(cur, cur + 2, strlen(cur + 2) + 1);
            } else if (idx > 4 && cur[-2] == '.' && cur[-3] == '.' && cur[-4] == '/') {
                int32_t i = 4;
                while (idx - i > 0 && cur[-i - 1] != '/') {
                    i++;
                }
                if (cur[-i - 1] == '/') {
                    idx -= i;
                    cur -= i;
                    memmove(cur, cur + i, strlen(cur + i) + 1);
                }
            }
            if (idx > 1 && c == '\0' && cur[-2] == '/') {
                cur[-2] = '\0';
            }
        }
    } while (c != '\0');
}

char* __full_path(const char* file, char path[MAXPATHLEN]) {
    if (file[0] != '/') {
        strlcpy(path, __cwd, MAXPATHLEN);
        if (__cwd[strlen(__cwd) - 1] != '/') {
            strlcat(path, "/", MAXPATHLEN);
        }
        strlcat(path, file, MAXPATHLEN);
    } else {
        strlcpy(path, file, MAXPATHLEN);
    }
    ps3SimplifyPath(path);
    return path;
}

int __librt_chdir_r(struct _reent* r, const char* dirname) {
    struct stat st;
    char path[MAXPATHLEN];
    if (!dirname) {
        r->_errno = EFAULT;
        return -1;
    }
    if (*dirname == '\0') {
        r->_errno = ENOENT;
        return -1;
    }
    __full_path(dirname, path);
    if (stat(path, &st) != 0) {
        return -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        r->_errno = ENOTDIR;
        return -1;
    }
    strcpy(__cwd, path);
    return 0;
}

char* __librt_getcwd_r(struct _reent* r, char* buf, size_t size) {
    if (size == 0) {
        r->_errno = EINVAL;
        return NULL;
    }
    if (size <= strlen(__cwd)) {
        r->_errno = ERANGE;
        return NULL;
    }
    if (buf == NULL) {
        buf = (char*)malloc(size);
        if (buf == NULL) {
            r->_errno = ENOMEM;
            return NULL;
        }
    }
    strcpy(buf, __cwd);
    return buf;
}

typedef struct {
    const char* name;
    uint32_t hash;
    int index;
} Ps3ZipHashSlot;

typedef struct {
    struct zip* za;
    Ps3ZipHashSlot* slots;
    uint32_t mask;
} Ps3ZipIndex;

#define PS3_MAX_ZIP_INDICES 16
static Ps3ZipIndex g_zipIndices[PS3_MAX_ZIP_INDICES];
static volatile int g_zipIndexSpin = 0;

extern int __real_zip_name_locate(struct zip* za, const char* fname, int flags);
extern int __real_zip_close(struct zip* za);

static uint32_t ps3Fnv1a(const char* s) {
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)(*s++);
        h *= 16777619u;
    }
    return h ? h : 1u;
}

static Ps3ZipIndex* ps3GetOrBuildZipIndex(struct zip* za) {
    if (!za) {
        return NULL;
    }
    for (int i = 0; i < PS3_MAX_ZIP_INDICES; ++i) {
        if (g_zipIndices[i].za == za && g_zipIndices[i].slots != NULL) {
            return &g_zipIndices[i];
        }
    }
    while (__sync_lock_test_and_set(&g_zipIndexSpin, 1)) {
    }
    for (int i = 0; i < PS3_MAX_ZIP_INDICES; ++i) {
        if (g_zipIndices[i].za == za && g_zipIndices[i].slots != NULL) {
            __sync_lock_release(&g_zipIndexSpin);
            return &g_zipIndices[i];
        }
    }
    int slotIdx = -1;
    for (int i = 0; i < PS3_MAX_ZIP_INDICES; ++i) {
        if (g_zipIndices[i].za == NULL) {
            slotIdx = i;
            break;
        }
    }
    if (slotIdx < 0) {
        __sync_lock_release(&g_zipIndexSpin);
        return NULL;
    }
    int numFiles = zip_get_num_files(za);
    if (numFiles <= 0) {
        __sync_lock_release(&g_zipIndexSpin);
        return NULL;
    }
    uint32_t cap = 64u;
    while (cap < (uint32_t)numFiles * 2u) {
        cap <<= 1;
    }
    Ps3ZipHashSlot* slots = (Ps3ZipHashSlot*)calloc(cap, sizeof(Ps3ZipHashSlot));
    if (!slots) {
        __sync_lock_release(&g_zipIndexSpin);
        return NULL;
    }
    uint32_t mask = cap - 1u;
    for (int i = 0; i < numFiles; ++i) {
        const char* name = zip_get_name(za, i, 0);
        if (!name) {
            continue;
        }
        uint32_t h = ps3Fnv1a(name);
        uint32_t pos = h & mask;
        while (slots[pos].name != NULL) {
            pos = (pos + 1u) & mask;
        }
        slots[pos].name = name;
        slots[pos].hash = h;
        slots[pos].index = i;
    }
    g_zipIndices[slotIdx].slots = slots;
    g_zipIndices[slotIdx].mask = mask;
    __asm__ __volatile__("lwsync" ::: "memory");
    g_zipIndices[slotIdx].za = za;
    __sync_lock_release(&g_zipIndexSpin);
    return &g_zipIndices[slotIdx];
}

int __wrap_zip_name_locate(struct zip* za, const char* fname, int flags) {
    if (!za || !fname || flags != 0) {
        return __real_zip_name_locate(za, fname, flags);
    }
    Ps3ZipIndex* idx = ps3GetOrBuildZipIndex(za);
    if (!idx || !idx->slots) {
        return __real_zip_name_locate(za, fname, flags);
    }
    uint32_t h = ps3Fnv1a(fname);
    uint32_t mask = idx->mask;
    uint32_t pos = h & mask;
    while (idx->slots[pos].name != NULL) {
        if (idx->slots[pos].hash == h && strcmp(idx->slots[pos].name, fname) == 0) {
            return idx->slots[pos].index;
        }
        pos = (pos + 1u) & mask;
    }
    return -1;
}

int __wrap_zip_close(struct zip* za) {
    if (za) {
        while (__sync_lock_test_and_set(&g_zipIndexSpin, 1)) {
        }
        for (int i = 0; i < PS3_MAX_ZIP_INDICES; ++i) {
            if (g_zipIndices[i].za == za) {
                g_zipIndices[i].za = NULL;
                free(g_zipIndices[i].slots);
                g_zipIndices[i].slots = NULL;
                g_zipIndices[i].mask = 0;
            }
        }
        __sync_lock_release(&g_zipIndexSpin);
    }
    return __real_zip_close(za);
}

static volatile int g_ps3QuitRequested = 0;
static int g_ps3HwInitialized = 0;
static FILE* g_ps3LogFile = NULL;
static Ps3UserConfig g_ps3Config = { 100, 100, 0, 1, 60, 0 };

static Ps3PadState g_padStates[4];
static uint32_t g_prevButtons[4];
static uint32_t g_latchedPressed[4];
static uint32_t g_suppressedGameMask[4];
static uint64_t g_rumbleStopUs[4];

#define PS3_AUDIO_RING_FRAMES 16384u
#define PS3_AUDIO_RING_MASK   (PS3_AUDIO_RING_FRAMES - 1u)
#define PS3_AUDIO_AHEAD_BLOCKS 8u

static float g_audioRing[PS3_AUDIO_RING_FRAMES * 2];
static volatile uint32_t g_audioWritePos = 0;
static volatile uint32_t g_audioReadPos = 0;
static volatile int g_audioThreadRunning = 0;
static volatile int32_t g_audioVolumePct = 100;
static u32 g_audioPortNum = 0;
static uint32_t g_audioNumBlocks = AUDIO_BLOCK_8;
static audioPortConfig g_audioConfig;
static sys_ppu_thread_t g_audioThreadId = 0;
static int g_audioReady = 0;
static float g_prevSampleL = 0.0f;
static float g_prevSampleR = 0.0f;
static double g_resamplePhase = 0.0;
static float g_resampHistL[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static float g_resampHistR[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
static int g_resampHistValid = 0;

static uint64_t ps3GetTimeUs(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000000ULL + ((uint64_t)nsec / 1000ULL);
}

static void ps3SysutilCallback(u64 status, u64 param, void* userdata) {
    (void)param;
    (void)userdata;
    if (status == SYSUTIL_EXIT_GAME) {
        g_ps3QuitRequested = 1;
    }
}

static void ps3EnsureDir(const char* path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        mkdir(path, 0777);
    }
}

static int ps3FileExists(const char* path, uint64_t* outSize) {
    struct stat st;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        if (outSize) {
            *outSize = (uint64_t)st.st_size;
        }
        return 1;
    }
    return 0;
}

static void ps3CopyFileIfNeeded(const char* src, const char* dst) {
    uint64_t srcSize = 0;
    uint64_t dstSize = 0;
    if (!ps3FileExists(src, &srcSize)) {
        return;
    }
    if (ps3FileExists(dst, &dstSize) && dstSize == srcSize) {
        return;
    }
    FILE* in = fopen(src, "rb");
    if (!in) {
        return;
    }
    FILE* out = fopen(dst, "wb");
    if (!out) {
        fclose(in);
        return;
    }
    uint8_t* buf = (uint8_t*)malloc(256 * 1024);
    if (buf) {
        size_t n;
        while ((n = fread(buf, 1, 256 * 1024, in)) > 0) {
            fwrite(buf, 1, n, out);
        }
        free(buf);
    }
    fflush(out);
    fsync(fileno(out));
    fclose(out);
    fclose(in);
}

static void ps3ConfigLoad(void) {
    char path[256];
    snprintf(path, sizeof(path), "%s/ps3_settings.cfg", PS3_ROOT_DIR);
    FILE* f = fopen(path, "r");
    if (!f) {
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        int val = 0;
        if (sscanf(line, "volume=%d", &val) == 1) {
            if (val < 0) val = 0;
            if (val > 150) val = 150;
            g_ps3Config.masterVolume = val;
        } else if (sscanf(line, "overscan=%d", &val) == 1) {
            if (val < 85) val = 85;
            if (val > 100) val = 100;
            g_ps3Config.overscanPercent = val;
        } else if (sscanf(line, "tex_filter=%d", &val) == 1) {
            if (val < 0 || val > 2) val = 0;
            g_ps3Config.texFilter = val;
        } else if (sscanf(line, "vsync=%d", &val) == 1) {
            g_ps3Config.vsyncEnabled = val ? 1 : 0;
        } else if (sscanf(line, "target_fps=%d", &val) == 1) {
            if (val != 20 && val != 30 && val != 60) val = 60;
            g_ps3Config.targetFps = val;
        } else if (sscanf(line, "swap_sticks=%d", &val) == 1) {
            g_ps3Config.swapSticks = val ? 1 : 0;
        }
    }
    fclose(f);
}

void ps3ConfigSave(void) {
    char path[256];
    snprintf(path, sizeof(path), "%s/ps3_settings.cfg", PS3_ROOT_DIR);
    FILE* f = fopen(path, "w");
    if (!f) {
        return;
    }
    fprintf(f, "volume=%d\n", (int)g_ps3Config.masterVolume);
    fprintf(f, "overscan=%d\n", (int)g_ps3Config.overscanPercent);
    fprintf(f, "tex_filter=%d\n", (int)g_ps3Config.texFilter);
    fprintf(f, "vsync=%d\n", (int)g_ps3Config.vsyncEnabled);
    fprintf(f, "target_fps=%d\n", (int)g_ps3Config.targetFps);
    fprintf(f, "swap_sticks=%d\n", (int)g_ps3Config.swapSticks);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
}

const Ps3UserConfig* ps3ConfigGet(void) {
    return &g_ps3Config;
}

void ps3ConfigSetVolume(int32_t vol) {
    if (vol < 0) vol = 0;
    if (vol > 150) vol = 150;
    g_ps3Config.masterVolume = vol;
    ps3AudioSetVolumePercent(vol);
}

void ps3ConfigSetOverscan(int32_t pct) {
    if (pct < 85) pct = 85;
    if (pct > 100) pct = 100;
    g_ps3Config.overscanPercent = pct;
    ps3RsxSetOverscanPercent(pct);
}

void ps3ConfigSetTexFilter(int32_t filter) {
    if (filter < 0 || filter > 2) filter = 0;
    g_ps3Config.texFilter = filter;
    ps3RsxSetTexFilterOverride(filter);
}

void ps3ConfigSetVsync(int32_t enabled) {
    g_ps3Config.vsyncEnabled = enabled ? 1 : 0;
    ps3RsxSetVsync(g_ps3Config.vsyncEnabled);
}

void ps3ConfigSetTargetFps(int32_t fps) {
    if (fps != 20 && fps != 30 && fps != 60) fps = 60;
    g_ps3Config.targetFps = fps;
    ps3ConfigApplyToEngine();
}

void ps3ConfigSetSwapSticks(int32_t swap) {
    g_ps3Config.swapSticks = swap ? 1 : 0;
}

static volatile int g_bootTraceSpin = 0;
static int g_bootTraceOpened = 0;
static char g_bootTraceLastBuf[256] = "init";

static inline s32 ps3RawFsOpen(const char* path, s32 oflags, s32* fd, u32 mode) {
    lv2syscall6(801, (u64)(uintptr_t)path, oflags, (u64)(uintptr_t)fd, mode, 0, 0);
    return_to_user_prog(s32);
}

static inline s32 ps3RawFsWrite(s32 fd, const void* ptr, u64 len, u64* written) {
    lv2syscall4(803, fd, (u64)(uintptr_t)ptr, len, (u64)(uintptr_t)written);
    return_to_user_prog(s32);
}

static inline s32 ps3RawFsClose(s32 fd) {
    lv2syscall1(804, fd);
    return_to_user_prog(s32);
}

static inline s32 ps3RawFsMkdir(const char* path, s32 mode) {
    lv2syscall2(811, (u64)(uintptr_t)path, mode);
    return_to_user_prog(s32);
}

static void ps3Lv2WriteLine(const char* path, int trunc, const char* line, u64 len) {
    s32 fd = -1;
    s32 flags = SYS_O_WRONLY | SYS_O_CREAT | (trunc ? SYS_O_TRUNC : SYS_O_APPEND);
    if (ps3RawFsOpen(path, flags, &fd, 0666) == 0 && fd >= 0) {
        u64 written = 0;
        ps3RawFsWrite(fd, line, len, &written);
        ps3RawFsClose(fd);
    }
}

void ps3BootTrace(const char* msg) {
    if (!msg) {
        return;
    }
    char line[320];
    size_t mlen = strlen(msg);
    if (mlen > sizeof(line) - 2) {
        mlen = sizeof(line) - 2;
    }
    memcpy(line, msg, mlen);
    line[mlen] = '\n';
    line[mlen + 1] = '\0';

    while (__sync_lock_test_and_set(&g_bootTraceSpin, 1)) {
    }
    size_t clen = mlen < (sizeof(g_bootTraceLastBuf) - 1) ? mlen : (sizeof(g_bootTraceLastBuf) - 1);
    memcpy(g_bootTraceLastBuf, msg, clen);
    g_bootTraceLastBuf[clen] = '\0';
    int trunc = (g_bootTraceOpened == 0);
    if (trunc) {
        ps3RawFsMkdir(PS3_ROOT_DIR, 0777);
        ps3RawFsMkdir("/dev_hdd0/tmp", 0777);
        g_bootTraceOpened = 1;
    }
    __sync_lock_release(&g_bootTraceSpin);

    ps3Lv2WriteLine(PS3_ROOT_DIR "/boot_trace.txt", trunc, line, (u64)(mlen + 1));
}

void ps3BootTraceFmt(const char* fmt, ...) {
    char buf[300];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    buf[sizeof(buf) - 1] = '\0';
    ps3BootTrace(buf);
}

const char* ps3BootTraceLast(void) {
    return g_bootTraceLastBuf;
}

void ps3BootQueryMem(unsigned long long* outTotalKb, unsigned long long* outAvailKb, unsigned long long* outSbrkUsedKb, unsigned long long* outSbrkTotalKb) {
    ps3_mem_info_t memInfo __attribute__((aligned(8))) = { 0, 0 };
    ps3GetUserMemory(&memInfo);
    if (outTotalKb) {
        *outTotalKb = (unsigned long long)memInfo.total_user_memory / 1024ULL;
    }
    if (outAvailKb) {
        *outAvailKb = (unsigned long long)memInfo.available_user_memory / 1024ULL;
    }
    if (outSbrkUsedKb) {
        *outSbrkUsedKb = (g_sbrkBase && g_sbrkCur >= g_sbrkBase) ? ((unsigned long long)(g_sbrkCur - g_sbrkBase) / 1024ULL) : 0ULL;
    }
    if (outSbrkTotalKb) {
        *outSbrkTotalKb = (g_sbrkBase && g_sbrkEnd >= g_sbrkBase) ? ((unsigned long long)(g_sbrkEnd - g_sbrkBase) / 1024ULL) : 0ULL;
    }
}

__attribute__((constructor(120))) static void ps3EarlyBootCtor(void) {
    ps3_mem_info_t memInfo __attribute__((aligned(8))) = { 0, 0 };
    ps3GetUserMemory(&memInfo);
    ps3BootTraceFmt("ctor120: start total=%u KB avail=%u KB",
        (unsigned)memInfo.total_user_memory / 1024U,
        (unsigned)memInfo.available_user_memory / 1024U);
}

static FILE* ps3LogOpen(void) {
    static const char* paths[] = {
        PS3_LOGS_DIR "/2ship_ps3.log",
        PS3_ROOT_DIR "/2ship_ps3.log",
        "/dev_hdd0/tmp/2ship_ps3.log",
        PS3_USRDIR_PATH "/2ship_ps3.log",
        "/dev_usb000/2ship_ps3.log",
    };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        FILE* f = fopen(paths[i], "a");
        if (f) {
            return f;
        }
    }
    return NULL;
}

void ps3HwLog(const char* fmt, ...) {
    static int openAttempts = 0;
    if (!g_ps3LogFile && openAttempts < 16) {
        openAttempts++;
        g_ps3LogFile = ps3LogOpen();
    }
    char traceBuf[300];
    va_list args;
    va_start(args, fmt);
    vsnprintf(traceBuf, sizeof(traceBuf), fmt, args);
    va_end(args);
    traceBuf[sizeof(traceBuf) - 1] = '\0';
    ps3BootTrace(traceBuf);
    if (g_ps3LogFile) {
        fprintf(g_ps3LogFile, "%s\n", traceBuf);
        fflush(g_ps3LogFile);
        fsync(fileno(g_ps3LogFile));
    }
}

int ps3HwInit(void) {
    if (g_ps3HwInitialized) {
        return 0;
    }

    sysModuleLoad(SYSMODULE_FS);
    sysModuleLoad(SYSMODULE_IO);
    sysModuleLoad(SYSMODULE_GCM_SYS);
    sysModuleLoad(SYSMODULE_AUDIO);
    sysModuleLoad(SYSMODULE_SYSUTIL);

    ps3EnsureDir(PS3_ROOT_DIR);
    ps3EnsureDir(PS3_SAVES_DIR);
    ps3EnsureDir(PS3_MODS_DIR);
    ps3EnsureDir(PS3_LOGS_DIR);
    ps3EnsureDir(PS3_DATA_DIR);
    ps3EnsureDir(PS3_ROOT_DIR "/presets");
    ps3EnsureDir(PS3_ROOT_DIR "/randomizer");

    ps3BootTrace("ps3HwInit: modules and dirs ok");
    ps3HwLog("boot: ps3HwInit begin");

    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, ps3SysutilCallback, NULL);

    ps3CopyFileIfNeeded(PS3_USRDIR_PATH "/2ship.o2r", PS3_ROOT_DIR "/2ship.o2r");
    uint64_t engineSize = 0;
    if (ps3FileExists(PS3_ROOT_DIR "/2ship.o2r", &engineSize)) {
        ps3HwLog("boot: 2ship.o2r on hdd %llu bytes", (unsigned long long)engineSize);
    } else if (ps3FileExists(PS3_USRDIR_PATH "/2ship.o2r", &engineSize)) {
        ps3HwLog("boot: 2ship.o2r only in usrdir %llu bytes", (unsigned long long)engineSize);
    } else {
        ps3HwLog("boot: 2ship.o2r not found");
    }

    ps3ConfigLoad();
    ps3HwLog("boot: config loaded");
    int inputOk = ps3InputInit();
    ps3HwLog("boot: input init %d", inputOk);
    int audioOk = ps3AudioInit();
    ps3AudioSetVolumePercent(g_ps3Config.masterVolume);
    ps3HwLog("boot: audio init %d", audioOk);

    chdir(PS3_ROOT_DIR);

    g_ps3HwInitialized = 1;
    ps3HwLog("boot: ps3HwInit complete");
    return 0;
}

void ps3HwPoll(void) {
    sysUtilCheckCallback();
    ps3InputPoll();
}

void ps3HwPollSysutilOnly(void) {
    sysUtilCheckCallback();
}

int ps3HwShouldQuit(void) {
    return g_ps3QuitRequested;
}

void ps3HwRequestQuit(void) {
    g_ps3QuitRequested = 1;
}

void ps3HwShutdown(void) {
    if (!g_ps3HwInitialized) {
        return;
    }
    ps3ConfigSave();
    ps3AudioShutdown();
    for (int i = 0; i < 4; ++i) {
        ps3InputSetRumble(i, 0, 0);
    }
    ioPadEnd();
    sysUtilUnregisterCallback(SYSUTIL_EVENT_SLOT0);
    if (g_ps3LogFile) {
        fclose(g_ps3LogFile);
        g_ps3LogFile = NULL;
    }
    g_ps3HwInitialized = 0;
}

int ps3InputInit(void) {
    memset(g_padStates, 0, sizeof(g_padStates));
    memset(g_prevButtons, 0, sizeof(g_prevButtons));
    memset(g_latchedPressed, 0, sizeof(g_latchedPressed));
    memset(g_suppressedGameMask, 0, sizeof(g_suppressedGameMask));
    memset(g_rumbleStopUs, 0, sizeof(g_rumbleStopUs));
    ioPadInit(7);
    for (int i = 0; i < 4; ++i) {
        ioPadSetPressMode(i, 1);
    }
    return 0;
}

void ps3InputPoll(void) {
    padInfo2 info;
    if (ioPadGetInfo2(&info) != 0) {
        return;
    }
    uint64_t nowUs = ps3GetTimeUs();
    for (int i = 0; i < 4; ++i) {
        Ps3PadState* st = &g_padStates[i];
        if ((info.port_status[i] & 1u) == 0) {
            st->connected = 0;
            st->buttons = 0;
            st->pressed = 0;
            st->released = g_prevButtons[i];
            g_prevButtons[i] = 0;
            g_latchedPressed[i] = 0;
            g_suppressedGameMask[i] = 0;
            st->lx = 0;
            st->ly = 0;
            st->rx = 0;
            st->ry = 0;
            st->l2_analog = 0;
            st->r2_analog = 0;
            continue;
        }
        st->connected = 1;
        if (g_rumbleStopUs[i] != 0 && nowUs >= g_rumbleStopUs[i]) {
            padActParam act;
            memset(&act, 0, sizeof(act));
            ioPadSetActDirect(i, &act);
            g_rumbleStopUs[i] = 0;
        }
        padData pdata;
        memset(&pdata, 0, sizeof(pdata));
        if (ioPadGetData(i, &pdata) != 0 || pdata.len < 8) {
            st->pressed = 0;
            st->released = 0;
            continue;
        }
        uint32_t b = 0;
        if (pdata.BTN_LEFT)     b |= PS3_BTN_LEFT;
        if (pdata.BTN_DOWN)     b |= PS3_BTN_DOWN;
        if (pdata.BTN_RIGHT)    b |= PS3_BTN_RIGHT;
        if (pdata.BTN_UP)       b |= PS3_BTN_UP;
        if (pdata.BTN_START)    b |= PS3_BTN_START;
        if (pdata.BTN_R3)       b |= PS3_BTN_R3;
        if (pdata.BTN_L3)       b |= PS3_BTN_L3;
        if (pdata.BTN_SELECT)   b |= PS3_BTN_SELECT;
        if (pdata.BTN_SQUARE)   b |= PS3_BTN_SQUARE;
        if (pdata.BTN_CROSS)    b |= PS3_BTN_CROSS;
        if (pdata.BTN_CIRCLE)   b |= PS3_BTN_CIRCLE;
        if (pdata.BTN_TRIANGLE) b |= PS3_BTN_TRIANGLE;
        if (pdata.BTN_R1)       b |= PS3_BTN_R1;
        if (pdata.BTN_L1)       b |= PS3_BTN_L1;
        if (pdata.BTN_R2 || pdata.PRE_R2 > 64) b |= PS3_BTN_R2;
        if (pdata.BTN_L2 || pdata.PRE_L2 > 64) b |= PS3_BTN_L2;

        st->pressed = b & ~g_prevButtons[i];
        st->released = g_prevButtons[i] & ~b;
        st->buttons = b;
        g_prevButtons[i] = b;
        g_latchedPressed[i] |= st->pressed;
        g_suppressedGameMask[i] &= b;

        int rawLx = ((int)pdata.ANA_L_H - 128) * 256;
        int rawLy = ((int)pdata.ANA_L_V - 128) * 256;
        int rawRx = ((int)pdata.ANA_R_H - 128) * 256;
        int rawRy = ((int)pdata.ANA_R_V - 128) * 256;

        if (rawLx < -32767) rawLx = -32767;
        if (rawLx >  32767) rawLx =  32767;
        if (rawLy < -32767) rawLy = -32767;
        if (rawLy >  32767) rawLy =  32767;
        if (rawRx < -32767) rawRx = -32767;
        if (rawRx >  32767) rawRx =  32767;
        if (rawRy < -32767) rawRy = -32767;
        if (rawRy >  32767) rawRy =  32767;

        if (abs(rawLx) < 3200) rawLx = 0;
        if (abs(rawLy) < 3200) rawLy = 0;
        if (abs(rawRx) < 3200) rawRx = 0;
        if (abs(rawRy) < 3200) rawRy = 0;

        if (g_ps3Config.swapSticks) {
            st->lx = (int16_t)rawRx;
            st->ly = (int16_t)rawRy;
            st->rx = (int16_t)rawLx;
            st->ry = (int16_t)rawLy;
        } else {
            st->lx = (int16_t)rawLx;
            st->ly = (int16_t)rawLy;
            st->rx = (int16_t)rawRx;
            st->ry = (int16_t)rawRy;
        }

        st->l2_analog = (uint8_t)pdata.PRE_L2;
        st->r2_analog = (uint8_t)pdata.PRE_R2;
    }
}

void ps3InputGetState(int port, Ps3PadState* out) {
    if (!out) {
        return;
    }
    if (port < 0 || port >= 4) {
        memset(out, 0, sizeof(*out));
        return;
    }
    *out = g_padStates[port];
}

uint32_t ps3InputConsumePressed(int port) {
    if (port < 0 || port >= 4) {
        return 0u;
    }
    uint32_t v = g_latchedPressed[port];
    g_latchedPressed[port] = 0u;
    return v;
}

void ps3InputSuppressUntilReleased(int port, uint32_t mask) {
    if (port < 0 || port >= 4) {
        return;
    }
    g_suppressedGameMask[port] |= (mask & g_padStates[port].buttons);
}

uint32_t ps3InputGetSuppressedMask(int port) {
    if (port < 0 || port >= 4) {
        return 0u;
    }
    return g_suppressedGameMask[port];
}

void ps3InputSetRumble(int port, uint8_t smallMotor, uint8_t largeMotor) {
    if (port < 0 || port >= 4) {
        return;
    }
    padActParam act;
    memset(&act, 0, sizeof(act));
    act.small_motor = smallMotor ? 1 : 0;
    act.large_motor = largeMotor;
    ioPadSetActDirect(port, &act);
    if (smallMotor || largeMotor) {
        g_rumbleStopUs[port] = ps3GetTimeUs() + 350000ULL;
    } else {
        g_rumbleStopUs[port] = 0;
    }
}

typedef struct {
    uint32_t seq;
    uint32_t frame;
    uint32_t stage;
    uint32_t a;
    uint32_t b;
    char name[48];
} Ps3WdEntry;

static volatile uint32_t g_wdFrame = 0;
static volatile uint32_t g_wdSeq = 0;
static Ps3WdEntry g_wdRing[8];
static volatile uint32_t g_wdStallPending = 0;
static volatile uint32_t g_wdLastStallMs = 0;
static volatile uint32_t g_wdLastStallFrame = 0;
static volatile uint32_t g_wdLastStallStage = 0;
static volatile uint32_t g_wdLastStallA = 0;
static volatile uint32_t g_wdLastStallB = 0;
static char g_wdLastStallName[48];

int ps3WdPopLastStall(uint32_t* outMs, uint32_t* outFrame, uint32_t* outStage,
                      uint32_t* outA, uint32_t* outB, char* outName, size_t nameCap) {
    if (!g_wdStallPending) {
        return 0;
    }
    __asm__ __volatile__("lwsync" ::: "memory");
    if (outMs) *outMs = g_wdLastStallMs;
    if (outFrame) *outFrame = g_wdLastStallFrame;
    if (outStage) *outStage = g_wdLastStallStage;
    if (outA) *outA = g_wdLastStallA;
    if (outB) *outB = g_wdLastStallB;
    if (outName && nameCap > 0) {
        size_t i = 0;
        for (; i + 1u < nameCap && i < sizeof(g_wdLastStallName) && g_wdLastStallName[i] != '\0'; ++i) {
            outName[i] = g_wdLastStallName[i];
        }
        outName[i] = '\0';
    }
    g_wdStallPending = 0;
    return 1;
}

void ps3WdBeat(uint32_t frame) {
    g_wdFrame = frame;
    __asm__ __volatile__("lwsync" ::: "memory");
}

void ps3WdSet(uint32_t stage, uint32_t a, uint32_t b, const char* name) {
    uint32_t seq = g_wdSeq + 1u;
    if (seq == 0u) {
        seq = 1u;
    }
    uint32_t slot = seq & 7u;
    Ps3WdEntry* e = &g_wdRing[slot];
    e->frame = g_wdFrame;
    e->stage = stage;
    e->a = a;
    e->b = b;
    if (name && name[0]) {
        size_t i = 0;
        for (; i + 1u < sizeof(e->name) && name[i] != '\0'; ++i) {
            e->name[i] = name[i];
        }
        e->name[i] = '\0';
    } else {
        e->name[0] = '\0';
    }
    e->seq = seq;
    __asm__ __volatile__("lwsync" ::: "memory");
    g_wdSeq = seq;
}

uint32_t ps3WdFrame(void) {
    return g_wdFrame;
}

int ps3WdTraceWindow(void) {
    return 0;
}

static void ps3AudioThreadEntry(void* arg) {
    (void)arg;
    float* portBuf = (float*)(uintptr_t)g_audioConfig.audioDataStart;
    volatile u64* readIndexAddr = (volatile u64*)(uintptr_t)g_audioConfig.readIndex;
    uint32_t nblk = g_audioNumBlocks ? g_audioNumBlocks : AUDIO_BLOCK_8;
    uint32_t aheadTarget = PS3_AUDIO_AHEAD_BLOCKS;
    if (aheadTarget + 2u >= nblk) {
        aheadTarget = (nblk > 3u) ? (nblk - 3u) : 1u;
    }
    uint32_t writeBlock = ((uint32_t)(*readIndexAddr) + 2u) % nblk;
    uint32_t lastBeatFrame = 0;
    uint32_t stallLoggedFrame = 0;
    uint64_t lastBeatUs = 0;

    while (g_audioThreadRunning) {
        uint32_t curFrame = g_wdFrame;
        if (curFrame != lastBeatFrame) {
            lastBeatFrame = curFrame;
            lastBeatUs = ps3GetTimeUs();
        } else if (curFrame > 0 && lastBeatUs != 0) {
            uint64_t nowUs = ps3GetTimeUs();
            uint32_t stallMs = (nowUs > lastBeatUs) ? (uint32_t)((nowUs - lastBeatUs) / 1000ULL) : 0u;
            if (stallMs >= 180u) {
                g_wdLastStallMs = stallMs;
                if (stallLoggedFrame != curFrame) {
                    uint32_t sNow = g_wdSeq;
                    Ps3WdEntry e = g_wdRing[sNow & 7u];
                    g_wdLastStallFrame = curFrame;
                    g_wdLastStallStage = e.stage;
                    g_wdLastStallA = e.a;
                    g_wdLastStallB = e.b;
                    size_t ni = 0;
                    for (; ni + 1u < sizeof(g_wdLastStallName) && e.name[ni] != '\0'; ++ni) {
                        g_wdLastStallName[ni] = e.name[ni];
                    }
                    g_wdLastStallName[ni] = '\0';
                    stallLoggedFrame = curFrame;
                }
                __asm__ __volatile__("lwsync" ::: "memory");
                g_wdStallPending = 1u;
            }
        }
        uint32_t hwBlock = (uint32_t)(*readIndexAddr) % nblk;
        uint32_t ahead = (writeBlock + nblk - hwBlock) % nblk;
        if (ahead == 0 || ahead >= nblk - 1u || ahead > aheadTarget + 2u) {
            writeBlock = (hwBlock + 2u) % nblk;
            ahead = 2u;
        }
        if (ahead >= aheadTarget) {
            usleep(1500);
            continue;
        }
        float* dst = portBuf + (writeBlock * AUDIO_BLOCK_SAMPLES * 2u);

        uint32_t r = g_audioReadPos;
        uint32_t w = g_audioWritePos;
        __asm__ __volatile__("lwsync" ::: "memory");
        uint32_t avail = (w - r) & PS3_AUDIO_RING_MASK;
        float vol = (float)g_audioVolumePct * 0.01f;

        for (uint32_t i = 0; i < AUDIO_BLOCK_SAMPLES; ++i) {
            float sL = 0.0f;
            float sR = 0.0f;
            if (avail > 0) {
                uint32_t idx = (r & PS3_AUDIO_RING_MASK) * 2u;
                sL = g_audioRing[idx] * vol;
                sR = g_audioRing[idx + 1u] * vol;
                r++;
                avail--;
                g_prevSampleL = sL;
                g_prevSampleR = sR;
            } else {
                g_prevSampleL *= 0.994f;
                g_prevSampleR *= 0.994f;
                if (g_prevSampleL > -1e-5f && g_prevSampleL < 1e-5f) g_prevSampleL = 0.0f;
                if (g_prevSampleR > -1e-5f && g_prevSampleR < 1e-5f) g_prevSampleR = 0.0f;
                sL = g_prevSampleL;
                sR = g_prevSampleR;
            }
            if (sL > 1.0f) sL = 1.0f;
            if (sL < -1.0f) sL = -1.0f;
            if (sR > 1.0f) sR = 1.0f;
            if (sR < -1.0f) sR = -1.0f;
            dst[i * 2u] = sL;
            dst[i * 2u + 1u] = sR;
        }
        __asm__ __volatile__("lwsync" ::: "memory");
        g_audioReadPos = r;
        writeBlock = (writeBlock + 1u) % nblk;
    }
    sysThreadExit(0);
}

int ps3AudioInit(void) {
    if (g_audioReady) {
        return 0;
    }
    if (audioInit() != 0) {
        return -1;
    }
    audioPortParam params;
    memset(&params, 0, sizeof(params));
    params.numChannels = AUDIO_PORT_2CH;
    params.numBlocks = AUDIO_BLOCK_16;
    params.attrib = AUDIO_PORT_INITLEVEL;
    params.level = 1.0f;

    g_audioNumBlocks = AUDIO_BLOCK_16;
    if (audioPortOpen(&params, &g_audioPortNum) != 0) {
        params.numBlocks = AUDIO_BLOCK_8;
        g_audioNumBlocks = AUDIO_BLOCK_8;
        if (audioPortOpen(&params, &g_audioPortNum) != 0) {
            audioQuit();
            return -1;
        }
    }
    if (audioGetPortConfig(g_audioPortNum, &g_audioConfig) != 0) {
        audioPortClose(g_audioPortNum);
        audioQuit();
        return -1;
    }

    memset(g_audioRing, 0, sizeof(g_audioRing));
    g_audioReadPos = 0;
    g_audioWritePos = 0;
    g_prevSampleL = 0.0f;
    g_prevSampleR = 0.0f;
    g_resamplePhase = 0.0;
    memset(g_resampHistL, 0, sizeof(g_resampHistL));
    memset(g_resampHistR, 0, sizeof(g_resampHistR));
    g_resampHistValid = 0;

    if (g_audioConfig.audioDataStart != 0 && g_audioConfig.portSize != 0) {
        memset((void*)(uintptr_t)g_audioConfig.audioDataStart, 0, g_audioConfig.portSize);
    }
    audioPortStart(g_audioPortNum);

    g_audioThreadRunning = 1;
    sysThreadCreate(&g_audioThreadId, ps3AudioThreadEntry, NULL, 100, 0x10000, THREAD_JOINABLE, "2ship_audio");
    g_audioReady = 1;
    return 0;
}

void ps3AudioShutdown(void) {
    if (!g_audioReady) {
        return;
    }
    g_audioThreadRunning = 0;
    u64 retval = 0;
    sysThreadJoin(g_audioThreadId, &retval);
    audioPortStop(g_audioPortNum);
    audioPortClose(g_audioPortNum);
    audioQuit();
    g_audioReady = 0;
}

uint32_t ps3AudioGetBufferedFrames(void) {
    uint32_t r = g_audioReadPos;
    uint32_t w = g_audioWritePos;
    return (w - r) & PS3_AUDIO_RING_MASK;
}

void ps3AudioClear(void) {
    g_audioReadPos = g_audioWritePos;
    g_resampHistValid = 0;
}

void ps3AudioSetVolumePercent(int32_t percent) {
    if (percent < 0) percent = 0;
    if (percent > 150) percent = 150;
    g_audioVolumePct = percent;
}

int32_t ps3AudioGetVolumePercent(void) {
    return g_audioVolumePct;
}

void ps3AudioQueueFloatStereo(const float* samples, uint32_t numFrames) {
    if (!g_audioReady || !samples || numFrames == 0) {
        return;
    }
    uint32_t r = g_audioReadPos;
    uint32_t w = g_audioWritePos;
    uint32_t used = (w - r) & PS3_AUDIO_RING_MASK;
    uint32_t freeFrames = (PS3_AUDIO_RING_FRAMES - 1u) - used;
    if (numFrames > freeFrames) {
        numFrames = freeFrames;
    }
    for (uint32_t i = 0; i < numFrames; ++i) {
        uint32_t idx = (w & PS3_AUDIO_RING_MASK) * 2u;
        g_audioRing[idx] = samples[i * 2u];
        g_audioRing[idx + 1u] = samples[i * 2u + 1u];
        w++;
    }
    __asm__ __volatile__("lwsync" ::: "memory");
    g_audioWritePos = w;
}

static inline void ps3FetchSrcSample(const int16_t* stereoSamples, uint32_t numFrames, int32_t idx,
                                     float* outL, float* outR) {
    const float inv32768 = 1.0f / 32768.0f;
    if (idx < 0) {
        int hIdx = 4 + idx;
        if (g_resampHistValid && hIdx >= 0 && hIdx < 4) {
            *outL = g_resampHistL[hIdx];
            *outR = g_resampHistR[hIdx];
            return;
        }
        idx = 0;
    }
    if ((uint32_t)idx >= numFrames) {
        idx = (int32_t)numFrames - 1;
    }
    *outL = (float)stereoSamples[(uint32_t)idx * 2u] * inv32768;
    *outR = (float)stereoSamples[(uint32_t)idx * 2u + 1u] * inv32768;
}

static inline float ps3Hermite4(float frac, float xm1, float x0, float x1, float x2) {
    float c = (x1 - xm1) * 0.5f;
    float v = x0 - x1;
    float w = c + v;
    float a = w + v + (x2 - x0) * 0.5f;
    float bNeg = w + a;
    return ((((a * frac) - bNeg) * frac + c) * frac + x0);
}

void ps3AudioQueueS16Resampled(const int16_t* stereoSamples, uint32_t numFrames, uint32_t srcRate) {
    if (!g_audioReady || !stereoSamples || numFrames == 0) {
        return;
    }
    if (srcRate == 0) {
        srcRate = 32000;
    }
    uint32_t buffered = ps3AudioGetBufferedFrames();
    double driftScale = 1.0;
    if (buffered > 5400) {
        driftScale = 1.003;
    } else if (buffered < 1400) {
        driftScale = 0.997;
    }
    double step = ((double)srcRate / 48000.0) * driftScale;

    uint32_t r = g_audioReadPos;
    uint32_t w = g_audioWritePos;
    uint32_t used = (w - r) & PS3_AUDIO_RING_MASK;
    uint32_t freeFrames = (PS3_AUDIO_RING_FRAMES - 1u) - used;

    double pos = g_resamplePhase;
    while (pos < (double)numFrames && freeFrames > 0) {
        int32_t i0 = (int32_t)pos;
        float frac = (float)(pos - (double)i0);

        float lm1, rm1, l0, r0, l1, r1, l2, r2;
        ps3FetchSrcSample(stereoSamples, numFrames, i0 - 1, &lm1, &rm1);
        ps3FetchSrcSample(stereoSamples, numFrames, i0,     &l0,  &r0);
        ps3FetchSrcSample(stereoSamples, numFrames, i0 + 1, &l1,  &r1);
        ps3FetchSrcSample(stereoSamples, numFrames, i0 + 2, &l2,  &r2);

        uint32_t idx = (w & PS3_AUDIO_RING_MASK) * 2u;
        g_audioRing[idx]      = ps3Hermite4(frac, lm1, l0, l1, l2);
        g_audioRing[idx + 1u] = ps3Hermite4(frac, rm1, r0, r1, r2);
        w++;
        freeFrames--;
        pos += step;
    }

    const float inv32768 = 1.0f / 32768.0f;
    for (int h = 0; h < 4; ++h) {
        int32_t srcIdx = (int32_t)numFrames - 4 + h;
        if (srcIdx < 0) srcIdx = 0;
        g_resampHistL[h] = (float)stereoSamples[(uint32_t)srcIdx * 2u] * inv32768;
        g_resampHistR[h] = (float)stereoSamples[(uint32_t)srcIdx * 2u + 1u] * inv32768;
    }
    g_resampHistValid = 1;

    g_resamplePhase = pos - (double)numFrames;
    if (g_resamplePhase < 0.0 || g_resamplePhase >= 1.0) {
        g_resamplePhase = 0.0;
    }
    __asm__ __volatile__("lwsync" ::: "memory");
    g_audioWritePos = w;
}

void ps3_sdl_render_cp(const char* label) {
    (void)label;
}

void ps3_sdl_flip_timeout(int ms) {
    (void)ms;
}

long pathconf(const char* path, int name) {
    (void)path;
    switch (name) {
        case _PC_PATH_MAX:
#ifdef PATH_MAX
            return PATH_MAX;
#else
            return 1024;
#endif
        case _PC_NAME_MAX:
#ifdef NAME_MAX
            return NAME_MAX;
#else
            return 255;
#endif
        default:
            errno = EINVAL;
            return -1;
    }
}

int fchmod(int fd, mode_t mode) {
    (void)fd;
    (void)mode;
    return 0;
}

typedef struct {
    void* ptr;
    sys_mem_addr_t ea;
} Ps3GameHeapBlock;

static Ps3GameHeapBlock g_gameHeapBlocks[8];

void* ps3AllocGameHeap(size_t size) {
    size_t alignedSize = (size + (size_t)(PS3_PAGE_SIZE_1M - 1ULL)) & ~(size_t)(PS3_PAGE_SIZE_1M - 1ULL);
    sys_mem_addr_t ea = 0;
    s32 ret = sysMemoryAllocate(alignedSize, SYS_MEMORY_PAGE_SIZE_1M, &ea);
    if (ret == 0 && ea != 0) {
        void* p = (void*)(uintptr_t)ea;
        memset(p, 0, alignedSize);
        for (int i = 0; i < 8; ++i) {
            if (g_gameHeapBlocks[i].ptr == NULL) {
                g_gameHeapBlocks[i].ptr = p;
                g_gameHeapBlocks[i].ea = ea;
                break;
            }
        }
        ps3BootTraceFmt("heap: lv2 %zu bytes -> %p", alignedSize, p);
        return p;
    }
    void* p = memalign(0x10, size);
    if (p) {
        memset(p, 0, size);
    }
    ps3BootTraceFmt("heap: fallback memalign %zu (lv2=%d) -> %p", size, (int)ret, p);
    return p;
}

void ps3FreeGameHeap(void* ptr) {
    if (!ptr) {
        return;
    }
    for (int i = 0; i < 8; ++i) {
        if (g_gameHeapBlocks[i].ptr == ptr) {
            sysMemoryFree(g_gameHeapBlocks[i].ea);
            g_gameHeapBlocks[i].ptr = NULL;
            g_gameHeapBlocks[i].ea = 0;
            return;
        }
    }
    free(ptr);
}
