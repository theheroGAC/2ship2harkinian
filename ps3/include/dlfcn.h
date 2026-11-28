#ifndef PS3_DLFCN_SHIM_H
#define PS3_DLFCN_SHIM_H

#ifdef __cplusplus
extern "C" {
#endif

#define RTLD_LAZY   1
#define RTLD_NOW    2
#define RTLD_GLOBAL 4
#define RTLD_LOCAL  8

typedef struct Dl_info {
    const char* dli_fname;
    void*       dli_fbase;
    const char* dli_sname;
    void*       dli_saddr;
} Dl_info;

static inline void* dlopen(const char* filename, int flags) {
    (void)filename;
    (void)flags;
    return 0;
}

static inline void* dlsym(void* handle, const char* symbol) {
    (void)handle;
    (void)symbol;
    return 0;
}

static inline int dlclose(void* handle) {
    (void)handle;
    return 0;
}

static inline const char* dlerror(void) {
    return "dlopen not supported on PS3";
}

static inline int dladdr(const void* addr, Dl_info* info) {
    (void)addr;
    if (info) {
        info->dli_fname = "/dev_hdd0/2ship2harkinian/EBOOT.BIN";
        info->dli_fbase = 0;
        info->dli_sname = 0;
        info->dli_saddr = 0;
    }
    return 1;
}

#ifdef __cplusplus
}
#endif

#endif
