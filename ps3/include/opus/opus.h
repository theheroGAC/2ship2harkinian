#ifndef PS3_OPUS_STUB_H
#define PS3_OPUS_STUB_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int16_t opus_int16;
typedef int32_t opus_int32;
typedef int64_t opus_int64;
typedef uint32_t opus_uint32;

typedef struct OpusHead {
    int version;
    int channel_count;
    unsigned pre_skip;
    opus_uint32 input_sample_rate;
    int output_gain;
    int mapping_family;
    int stream_count;
    int coupled_count;
    unsigned char mapping[255];
} OpusHead;

#ifdef __cplusplus
}
#endif

#endif
