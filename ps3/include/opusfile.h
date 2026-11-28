#ifndef PS3_OPUSFILE_STUB_H
#define PS3_OPUSFILE_STUB_H

#include <opus/opus.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OggOpusFile OggOpusFile;

static inline OggOpusFile* op_open_memory(const unsigned char* data, size_t size, int* error) {
    (void)data;
    (void)size;
    if (error) {
        *error = -1;
    }
    return NULL;
}

static inline void op_free(OggOpusFile* of) {
    (void)of;
}

static inline const OpusHead* op_head(const OggOpusFile* of, int li) {
    (void)of;
    (void)li;
    return NULL;
}

static inline opus_int64 op_pcm_total(const OggOpusFile* of, int li) {
    (void)of;
    (void)li;
    return 0;
}

static inline opus_int64 op_raw_total(const OggOpusFile* of, int li) {
    (void)of;
    (void)li;
    return 0;
}

static inline int op_pcm_seek(OggOpusFile* of, opus_int64 pcm_offset) {
    (void)of;
    (void)pcm_offset;
    return -1;
}

static inline int op_read(OggOpusFile* of, opus_int16* pcm, int buf_size, int* li) {
    (void)of;
    (void)pcm;
    (void)buf_size;
    if (li) {
        *li = 0;
    }
    return 0;
}

#ifdef __cplusplus
}
#endif

#endif
