#ifndef PS3_ZIP_SHIM_H
#define PS3_ZIP_SHIM_H

#include_next <zip.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct zip zip_t;
typedef struct zip_file zip_file_t;
typedef struct zip_source zip_source_t;
typedef struct zip zip_error_t;

#ifndef ZIP_RDONLY
#define ZIP_RDONLY 0
#endif

#ifndef ZIP_FL_ENC_UTF_8
#define ZIP_FL_ENC_UTF_8 0
#endif

#ifndef ZIP_FL_OVERWRITE
#define ZIP_FL_OVERWRITE 8192
#endif

static inline int zip_get_num_entries(zip_t* za, int flags) {
    (void)flags;
    return zip_get_num_files(za);
}

static inline int zip_file_add(zip_t* za, const char* name, zip_source_t* s, int flags) {
    int idx = zip_name_locate(za, name, 0);
    if (idx >= 0 && (flags & ZIP_FL_OVERWRITE)) {
        return zip_replace(za, idx, s);
    }
    return zip_add(za, name, s);
}

static inline zip_error_t* zip_get_error(zip_t* za) {
    return za;
}

static inline const char* zip_error_strerror(zip_error_t* ze) {
    return zip_strerror(ze);
}

static inline int zip_error_code_zip(zip_error_t* ze) {
    int zep = 0;
    int sep = 0;
    zip_error_get(ze, &zep, &sep);
    return zep;
}

static inline void zip_discard(zip_t* za) {
    zip_unchange_all(za);
    zip_close(za);
}

#ifdef __cplusplus
}
#endif

#endif
