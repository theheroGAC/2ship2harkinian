#include "gfx_rsx.h"
#include "ps3_hw.h"
#include "ps3_diag.h"
#include "ship/Context.h"
#include "fast/Fast3dGui.h"
#include "fast/Fast3dWindow.h"
#include "fast/interpreter.h"
#include "fast/lus_gbi.h"
#include <imgui.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <unistd.h>
#include <math.h>
#include <vector>
#include <unordered_map>

#include <ppu-lv2.h>
#include <sys/memory.h>
#include <sys/systime.h>
#include <rsx/rsx.h>
#include <rsx/gcm_sys.h>
#include <sysutil/video.h>

extern "C" {
extern const u8 f3d_vp_bin[];
extern const u32 f3d_vp_bin_size;
extern const u8 f3d1_fp_bin[];
extern const u32 f3d1_fp_bin_size;
extern const u8 f3d2_fp_bin[];
extern const u32 f3d2_fp_bin_size;
extern const u8 ui_vp_bin[];
extern const u32 ui_vp_bin_size;
extern const u8 ui_fp_bin[];
extern const u32 ui_fp_bin_size;
void ps3BootQueryMem(unsigned long long* outTotalKb, unsigned long long* outAvailKb,
                     unsigned long long* outSbrkUsedKb, unsigned long long* outSbrkTotalKb);
int ps3WdPopLastStall(uint32_t* outMs, uint32_t* outFrame, uint32_t* outStage,
                      uint32_t* outA, uint32_t* outB, char* outName, size_t nameCap);
}

namespace Fast {

struct ShaderProgram {
    uint64_t shader_id0;
    uint64_t shader_id1;
    struct CCFeatures cc;
    uint8_t num_inputs;
    bool used_textures[2];
    float cyc_consts[2][28][4];
    float misc0[4];
    float misc1[4];
    float cyc2_flag[4];
    rsxFragmentProgram specFp;
    uint8_t* specUcode;
    uint32_t specSize;
    uint32_t specQwords;
    bool specValid;
    bool specDynamic;
    bool specUsesClamp[2];
    bool specUsesNoise;
    bool specUsesGray;
    int16_t specClampQword[2];
    int16_t specNoiseQword;
    int16_t specGrayQword;
    uint8_t* staticFpPtr;
    uint32_t staticFpOffset;
};

}

#define RSX_CB_SIZE           0x400000
#define RSX_HOST_SIZE         (8 * 1024 * 1024)
#define RSX_MAX_TEXTURES      4096
#define RSX_VTX_POOL_SIZE     (8 * 1024 * 1024)
#define RSX_UI_POOL_SIZE      (2 * 1024 * 1024)
#define RSX_FP_POOL_SIZE      (2 * 1024 * 1024)
#define RSX_FRAME_LABEL_ID    64
#define RSX_MAX_DEFERRED_FREE 1024

#define RSX_REMAP_RGBA \
    ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_A_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_R_SHIFT))

#define RSX_REMAP_XRGB \
    ((GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_B_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_G_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_REMAP << GCM_TEXTURE_REMAP_TYPE_R_SHIFT) | \
     (GCM_TEXTURE_REMAP_TYPE_ONE << GCM_TEXTURE_REMAP_TYPE_A_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_B << GCM_TEXTURE_REMAP_COLOR_B_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_G << GCM_TEXTURE_REMAP_COLOR_G_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_R << GCM_TEXTURE_REMAP_COLOR_R_SHIFT) | \
     (GCM_TEXTURE_REMAP_COLOR_A << GCM_TEXTURE_REMAP_COLOR_A_SHIFT))

typedef struct RsxTexture {
    uint32_t* vramPtr;
    uint32_t offset;
    uint32_t capacity;
    uint16_t width;
    uint16_t height;
    uint32_t pitch;
    uint32_t cms;
    uint32_t cmt;
    int linearFilter;
    int allocated;
    int isFbTex;
    uint8_t isSwizzled;
    uint32_t lastUsedFrame;
} RsxTexture;

typedef struct RsxFramebuffer {
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t colorOffset;
    uint32_t* colorPtr;
    uint32_t texId;
    bool invertY;
    bool dirty;
} RsxFramebuffer;

typedef struct UiVertex {
    float x, y, z, w;
    float u, v;
    uint8_t r, g, b, a;
} UiVertex;

typedef struct {
    void* ptr;
    uint32_t frame;
} RsxDeferredFreeEntry;

static gcmContextData* g_gcmCtx = NULL;
static void* g_hostAddr = NULL;
static uint32_t g_displayWidth = 1280;
static uint32_t g_displayHeight = 720;
static uint32_t g_colorPitch = 0;
static uint32_t g_depthPitch = 0;
static void* g_colorBuffers[2] = { NULL, NULL };
static uint32_t g_colorOffsets[2] = { 0, 0 };
static void* g_depthBuffer = NULL;
static uint32_t g_depthOffset = 0;
static uint32_t g_curFb = 0;
static int g_rsxReady = 0;
static int g_vsyncEnabled = 1;
static int g_overscanPct = 100;

static volatile uint32_t* g_frameLabel = NULL;
static uint32_t g_frameCount = 0;
static uint32_t g_drawsThisFrame = 0;
static int g_drewToScreenThisFrame = 0;
static uint32_t g_fifoBeginOffset = 0;
static int g_fifoBeginValid = 0;
static uint32_t g_fifoWraps = 0;

static RsxDeferredFreeEntry g_deferredFrees[RSX_MAX_DEFERRED_FREE];
static uint32_t g_deferredFreeCount = 0;

static uint8_t* g_vtxPool[2] = { NULL, NULL };
static uint32_t g_vtxPoolBaseOffset[2] = { 0, 0 };
static uint32_t g_vtxPoolPos = 0;

static uint8_t* g_uiPool[2] = { NULL, NULL };
static uint32_t g_uiPoolBaseOffset[2] = { 0, 0 };
static uint32_t g_uiPoolPos = 0;

static uint8_t* g_fpPool[2] = { NULL, NULL };
static uint32_t g_fpPoolBaseOffset[2] = { 0, 0 };
static uint32_t g_fpPoolPos = 0;
static uint32_t g_fpParamOffset = 0;

typedef struct {
    int valid;
    int kind;
    uint32_t fpOffset;
    uint64_t id0;
    uint64_t id1;
    float clampv[2][4];
    float texinfo[2][4];
    float noise0[4];
    float gray[4];
} RsxFpCache;

static RsxFpCache g_fpCache;
static int g_loadedVpKind = 0;
static uint16_t g_boundAttrMask = 0xFFFFu;
typedef struct {
    uint8_t valid;
    uint32_t offset;
    uint16_t w;
    uint16_t h;
    uint32_t pitch;
    uint8_t swz;
    uint8_t remap;
    uint8_t minF;
    uint8_t ws;
    uint8_t wt;
} RsxTexUnitCache;
static RsxTexUnitCache g_texUnitCache[2];
static uint8_t g_bufWaitDone = 0;
static uint8_t g_inGameStartFrame = 0;
static uint64_t g_perfWindowStartUs = 0;
static uint32_t g_perfWindowFrames = 0;
static uint32_t g_perfWindowDraws = 0;
static uint32_t g_specDraws = 0;
static uint32_t g_fallbackDraws = 0;
static uint32_t g_perfWindowVerts = 0;
static uint32_t g_perfWindowTexUp = 0;
static uint64_t g_perfWindowCpuUs = 0;
static uint64_t g_perfWindowFlipUs = 0;
static uint64_t g_frameStartUs = 0;
static uint32_t g_curFrameCpuUs = 0;
static uint32_t g_curFrameTexUp = 0;
static uint32_t g_vtxWrapCount = 0;
static uint32_t g_fpWrapCount = 0;
static uint64_t g_prevFlipDoneUs = 0;
static uint32_t g_toFifo = 0;
static uint32_t g_toLbl = 0;
static uint32_t g_toFlip = 0;
static uint32_t g_toIdle = 0;
static uint32_t g_flipErr = 0;

typedef struct {
    uint32_t frame;
    uint32_t deltaUs;
    uint32_t cpuUs;
    uint32_t flipUs;
    uint32_t draws;
    uint32_t stage;
    uint16_t texUp;
    uint16_t wraps;
    uint16_t vtxWraps;
    uint16_t fpWraps;
    char name[24];
} RsxSpikeEntry;

static RsxSpikeEntry g_spikeRing[32];
static uint32_t g_spikeTotal = 0;
static uint32_t g_spikeDumped = 0;

static void rsxAppendUsbLog(const char* line) {
    if (!line) {
        return;
    }
    FILE* f = fopen("/dev_usb000/2ship_log.txt", "a");
    if (f) {
        fprintf(f, "%s\n", line);
        fclose(f);
    }
}

static inline uint64_t rsxGetTimeUs(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000000ULL + ((uint64_t)nsec / 1000ULL);
}

static rsxVertexProgram* g_f3dVp = NULL;
static void* g_f3dVpUcode = NULL;

static rsxFragmentProgram* g_f3d1Fp = NULL;
static void* g_f3d1FpUcode = NULL;
static uint32_t g_f3d1FpSize = 0;

static rsxFragmentProgram* g_f3d2Fp = NULL;
static void* g_f3d2FpUcode = NULL;
static uint32_t g_f3d2FpSize = 0;

static rsxVertexProgram* g_uiVp = NULL;
static void* g_uiVpUcode = NULL;
static rsxProgramConst* g_uiVpMvpConst = NULL;

static rsxFragmentProgram* g_uiFp = NULL;
static void* g_uiFpUcode = NULL;
static uint32_t g_uiFpSize = 0;
static rsxProgramConst* g_uiFpTexMixConst = NULL;
static uint8_t* g_uiFpVram[2] = { NULL, NULL };
static uint32_t g_uiFpVramOffset[2] = { 0, 0 };
static uint8_t g_fpStageBuf[16384] __attribute__((aligned(64)));

static uint32_t* g_whiteTexPtr = NULL;
static uint32_t g_whiteTexOffset = 0;
static uint32_t* g_zeroTexPtr = NULL;
static uint32_t g_zeroTexOffset = 0;

static RsxTexture g_textures[RSX_MAX_TEXTURES];
static uint32_t g_numTextures = 1;
static int g_activeTile = 0;
static uint32_t g_boundTex[2] = { 0, 0 };
static Fast::FilteringMode g_filterMode = Fast::FILTER_THREE_POINT;

struct RsxShaderKey {
    uint64_t id0;
    uint64_t id1;
    bool operator==(const RsxShaderKey& o) const {
        return id0 == o.id0 && id1 == o.id1;
    }
};

struct RsxShaderKeyHash {
    size_t operator()(const RsxShaderKey& k) const {
        return (size_t)(k.id0 ^ (k.id1 * 11400714819323198485ULL));
    }
};

static std::vector<Fast::ShaderProgram*> g_shaderPool;
static std::unordered_map<RsxShaderKey, Fast::ShaderProgram*, RsxShaderKeyHash> g_shaderMap;
static Fast::ShaderProgram* g_shaderMru[2] = { NULL, NULL };
static Fast::ShaderProgram* g_curShader = NULL;
static std::vector<RsxFramebuffer> g_framebuffers;
static int g_activeFbId = 0;

static int g_vpX = 0;
static int g_vpY = 0;
static int g_vpW = 1280;
static int g_vpH = 720;
static int g_scX = 0;
static int g_scY = 0;
static uint32_t g_scW = 1280;
static uint32_t g_scH = 720;
static int g_currentBlendEnable = 0;
static uint32_t g_noiseFrame = 0;
static float g_noiseScale = 1.0f;

static rsxProgramConst* g_f1Clamp[2];
static rsxProgramConst* g_f1TexInfo[2];
static rsxProgramConst* g_f1NoiseP0;
static rsxProgramConst* g_f1NoiseP1;
static rsxProgramConst* g_f1Misc0;
static rsxProgramConst* g_f1Misc1;
static rsxProgramConst* g_f1WrapConsts;
static rsxProgramConst* g_f1AlphaConsts;
static rsxProgramConst* g_f1GrayColor;
static rsxProgramConst* g_f1Cyc0[28];

static rsxProgramConst* g_f2Clamp[2];
static rsxProgramConst* g_f2TexInfo[2];
static rsxProgramConst* g_f2NoiseP0;
static rsxProgramConst* g_f2NoiseP1;
static rsxProgramConst* g_f2Misc0;
static rsxProgramConst* g_f2Misc1;
static rsxProgramConst* g_f2WrapConsts;
static rsxProgramConst* g_f2AlphaConsts;
static rsxProgramConst* g_f2GrayColor;
static rsxProgramConst* g_f2Cyc0[28];
static rsxProgramConst* g_f2Cyc1[28];
static rsxProgramConst* g_f2Cyc2Flag;

static const char* kCyc0Names[28] = {
    "c0_a_rgb0", "c0_a_rgb1", "c0_a_rgb2", "c0_a_rgb3", "c0_a_alp0", "c0_a_alp1", "c0_a_alp2",
    "c0_b_rgb0", "c0_b_rgb1", "c0_b_rgb2", "c0_b_rgb3", "c0_b_alp0", "c0_b_alp1", "c0_b_alp2",
    "c0_c_rgb0", "c0_c_rgb1", "c0_c_rgb2", "c0_c_rgb3", "c0_c_alp0", "c0_c_alp1", "c0_c_alp2",
    "c0_d_rgb0", "c0_d_rgb1", "c0_d_rgb2", "c0_d_rgb3", "c0_d_alp0", "c0_d_alp1", "c0_d_alp2"
};

static const char* kCyc1Names[28] = {
    "c1_a_rgb0", "c1_a_rgb1", "c1_a_rgb2", "c1_a_rgb3", "c1_a_alp0", "c1_a_alp1", "c1_a_alp2",
    "c1_b_rgb0", "c1_b_rgb1", "c1_b_rgb2", "c1_b_rgb3", "c1_b_alp0", "c1_b_alp1", "c1_b_alp2",
    "c1_c_rgb0", "c1_c_rgb1", "c1_c_rgb2", "c1_c_rgb3", "c1_c_alp0", "c1_c_alp1", "c1_c_alp2",
    "c1_d_rgb0", "c1_d_rgb1", "c1_d_rgb2", "c1_d_rgb3", "c1_d_alp0", "c1_d_alp1", "c1_d_alp2"
};

static inline bool rsxIsScreenFb(int fbId) {
    return fbId >= 0 && fbId <= 2;
}

static inline void rsxWriteWords(void* dst, const void* src, uint32_t bytes) {
    memcpy(dst, src, bytes);
    __asm__ __volatile__("eieio" ::: "memory");
}

static inline void rsxPatchFpConst4(uint8_t* ucodeBuf, uint32_t ucodeSize,
                                    const rsxFragmentProgram* fp,
                                    const rsxProgramConst* param,
                                    const float val[4]) {
    if (!ucodeBuf || !fp || !param || param->index == 0xFFFFFFFFu) {
        return;
    }
    rsxConstOffsetTable* coTable = rsxFragmentProgramGetConstOffsetTable(fp, param->index);
    if (!coTable || coTable->num == 0) {
        return;
    }
    uint32_t raw[4];
    memcpy(raw, val, 16);
    uint32_t swapped[4];
    for (int k = 0; k < 4; ++k) {
        swapped[k] = (raw[k] << 16) | (raw[k] >> 16);
    }
    for (uint32_t i = 0; i < coTable->num; ++i) {
        uint32_t off = coTable->offset[i];
        if (off + 16u <= ucodeSize) {
            memcpy(ucodeBuf + off, swapped, 16);
        }
    }
}

static void ps3RsxEnsureFifoSpace(uint32_t minBytes) {
    if (!g_gcmCtx) {
        return;
    }
    uintptr_t beg = (uintptr_t)g_gcmCtx->begin;
    uintptr_t end = (uintptr_t)g_gcmCtx->end;
    uintptr_t cur = (uintptr_t)g_gcmCtx->current;
    uintptr_t total = (end > beg) ? (end - beg) : 0;
    if (total > 8192u && (uintptr_t)minBytes > (total / 3u)) {
        minBytes = (uint32_t)(total / 3u);
    }
    if (cur >= beg && cur < end && (end - cur) >= (uintptr_t)minBytes) {
        return;
    }
    if (cur <= beg) {
        g_gcmCtx->current = g_gcmCtx->begin;
        return;
    }

    if (!g_fifoBeginValid) {
        if (gcmAddressToOffset((void*)beg, &g_fifoBeginOffset) != 0) {
            return;
        }
        g_fifoBeginValid = 1;
    }
    uint32_t begOff = g_fifoBeginOffset;

    uint32_t curOff = 0;
    if (gcmAddressToOffset((void*)cur, &curOff) != 0) {
        return;
    }

    gcmControlRegister* ctrl = gcmGetControlRegister();
    __asm__ __volatile__("sync" ::: "memory");
    ctrl->put = curOff;
    __asm__ __volatile__("eieio" ::: "memory");
    ps3WdSet(46, g_fifoWraps, minBytes, "RSX_FifoWait");

    uint32_t waits1 = 0;
    while (ctrl->get != curOff) {
        if ((waits1 & 63u) == 0u) {
            ps3HwPollSysutilOnly();
            if (ps3HwShouldQuit()) {
                break;
            }
        }
        if (++waits1 > 50000u) {
            g_toFifo++;
            break;
        }
        if (waits1 >= 64u) {
            usleep(50);
        }
    }

    volatile uint32_t* jumpSlot = (volatile uint32_t*)cur;
    *jumpSlot = 0x20000000u | begOff;
    __asm__ __volatile__("sync" ::: "memory");
    ctrl->put = begOff;
    __asm__ __volatile__("eieio" ::: "memory");

    uint32_t waits2 = 0;
    while (ctrl->get != begOff) {
        if ((waits2 & 63u) == 0u) {
            ps3HwPollSysutilOnly();
            if (ps3HwShouldQuit()) {
                break;
            }
        }
        if (++waits2 > 50000u) {
            g_toFifo++;
            break;
        }
        if (waits2 >= 64u) {
            usleep(50);
        }
    }

    g_gcmCtx->current = g_gcmCtx->begin;
    g_fifoWraps++;
    if (g_fifoWraps <= 3u) {
        ps3BootTraceFmt("rsx: fifo wrap #%u ok w1=%u w2=%u beg=0x%x cur=0x%x",
                        (unsigned)g_fifoWraps, (unsigned)waits1, (unsigned)waits2,
                        (unsigned)begOff, (unsigned)curOff);
    }
}

static void rsxWaitIdle(void) {
    static uint32_t s_syncVal = 100;
    ps3WdSet(43, g_frameCount, s_syncVal, "RSX_WaitIdle");
    ps3RsxEnsureFifoSpace(4096);
    volatile uint32_t* label = gcmGetLabelAddress(RSX_FRAME_LABEL_ID + 1);
    s_syncVal++;
    rsxSetWriteBackendLabel(g_gcmCtx, RSX_FRAME_LABEL_ID + 1, s_syncVal);
    rsxFlushBuffer(g_gcmCtx);
    uint32_t waits = 0;
    while (*label != s_syncVal) {
        if (++waits > 100000u) {
            g_toIdle++;
            break;
        }
        if (waits >= 64u) {
            usleep(10);
        }
    }
}

static void rsxCollectDeferredFrees(int forceAll) {
    uint32_t completedFrame = g_frameLabel ? *g_frameLabel : 0;
    uint32_t outIdx = 0;
    for (uint32_t i = 0; i < g_deferredFreeCount; ++i) {
        if (forceAll || (int32_t)(completedFrame - g_deferredFrees[i].frame) >= 0) {
            rsxFree(g_deferredFrees[i].ptr);
        } else {
            g_deferredFrees[outIdx++] = g_deferredFrees[i];
        }
    }
    g_deferredFreeCount = outIdx;
}

static void rsxDeferredFree(void* ptr, uint32_t usedFrame) {
    if (!ptr) {
        return;
    }
    uint32_t completedFrame = g_frameLabel ? *g_frameLabel : 0;
    if (usedFrame == 0 || (int32_t)(completedFrame - usedFrame) >= 0) {
        rsxFree(ptr);
        return;
    }
    if (g_deferredFreeCount >= RSX_MAX_DEFERRED_FREE) {
        rsxCollectDeferredFrees(0);
        if (g_deferredFreeCount >= RSX_MAX_DEFERRED_FREE) {
            rsxWaitIdle();
            rsxCollectDeferredFrees(1);
            rsxFree(ptr);
            return;
        }
    }
    g_deferredFrees[g_deferredFreeCount].ptr = ptr;
    g_deferredFrees[g_deferredFreeCount].frame = usedFrame;
    g_deferredFreeCount++;
}

static void rsxBindScreenSurface(void) {
    gcmSurface sf;
    memset(&sf, 0, sizeof(sf));
    sf.colorFormat = GCM_SURFACE_X8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX;
    sf.colorOffset[0] = g_colorOffsets[g_curFb];
    sf.colorPitch[0] = g_colorPitch;
    sf.width = g_displayWidth;
    sf.height = g_displayHeight;

    sf.colorLocation[1] = GCM_LOCATION_RSX;
    sf.colorLocation[2] = GCM_LOCATION_RSX;
    sf.colorLocation[3] = GCM_LOCATION_RSX;
    sf.colorOffset[1] = 0;
    sf.colorOffset[2] = 0;
    sf.colorOffset[3] = 0;
    sf.colorPitch[1] = 64;
    sf.colorPitch[2] = 64;
    sf.colorPitch[3] = 64;

    sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation = GCM_LOCATION_RSX;
    sf.depthOffset = g_depthOffset;
    sf.depthPitch = g_depthPitch;

    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.x = 0;
    sf.y = 0;

    rsxSetSurface(g_gcmCtx, &sf);
}

static void rsxBindOffscreenSurface(int fbId) {
    if (!g_gcmCtx || fbId < 0 || fbId >= (int)g_framebuffers.size() || !g_framebuffers[fbId].colorPtr) {
        rsxBindScreenSurface();
        return;
    }
    const RsxFramebuffer& fb = g_framebuffers[fbId];
    gcmSurface sf;
    memset(&sf, 0, sizeof(sf));
    sf.colorFormat = GCM_SURFACE_X8R8G8B8;
    sf.colorTarget = GCM_SURFACE_TARGET_0;
    sf.colorLocation[0] = GCM_LOCATION_RSX;
    sf.colorOffset[0] = fb.colorOffset;
    sf.colorPitch[0] = fb.pitch;
    sf.width = (u16)fb.width;
    sf.height = (u16)fb.height;

    sf.colorLocation[1] = GCM_LOCATION_RSX;
    sf.colorLocation[2] = GCM_LOCATION_RSX;
    sf.colorLocation[3] = GCM_LOCATION_RSX;
    sf.colorOffset[1] = 0;
    sf.colorOffset[2] = 0;
    sf.colorOffset[3] = 0;
    sf.colorPitch[1] = 64;
    sf.colorPitch[2] = 64;
    sf.colorPitch[3] = 64;

    sf.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    sf.depthLocation = GCM_LOCATION_RSX;
    sf.depthOffset = g_depthOffset;
    sf.depthPitch = g_depthPitch;

    sf.type = GCM_SURFACE_TYPE_LINEAR;
    sf.antiAlias = GCM_SURFACE_CENTER_1;
    sf.x = 0;
    sf.y = 0;

    rsxSetSurface(g_gcmCtx, &sf);
    for (int i = 0; i < 8; ++i) {
        rsxSetViewportClip(g_gcmCtx, i, (u16)fb.width, (u16)fb.height);
    }
    rsxSetScissor(g_gcmCtx, 0, 0, (u16)fb.width, (u16)fb.height);
}

static void rsxGpuBlitRect(uint32_t dstOffset, uint32_t dstPitch, uint32_t dstX, uint32_t dstY,
                           uint32_t srcOffset, uint32_t srcPitch, uint32_t srcX, uint32_t srcY,
                           uint32_t width, uint32_t height) {
    if (width == 0 || height == 0 || dstOffset == srcOffset) {
        return;
    }
    ps3RsxEnsureFifoSpace(4096);
    rsxSetWaitForIdle(g_gcmCtx);
    for (uint32_t y = 0; y < height; y += 1024u) {
        uint32_t h = (height - y < 1024u) ? (height - y) : 1024u;
        for (uint32_t x = 0; x < width; x += 1024u) {
            uint32_t w = (width - x < 1024u) ? (width - x) : 1024u;
            rsxSetTransferImage(g_gcmCtx, GCM_TRANSFER_LOCAL_TO_LOCAL,
                                dstOffset, dstPitch, dstX + x, dstY + y,
                                srcOffset, srcPitch, srcX + x, srcY + y,
                                w, h, 4);
        }
    }
    rsxSetWaitForIdle(g_gcmCtx);
    rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
    rsxFlushBuffer(g_gcmCtx);
}

static void rsxApplyViewport(int x, int y, int width, int height) {
    u16 vx = (u16)(x < 0 ? 0 : x);
    u16 vy = (u16)(y < 0 ? 0 : y);
    u16 vw = (u16)(width <= 0 ? 1 : width);
    u16 vh = (u16)(height <= 0 ? 1 : height);
    u16 cw = (u16)(vx + vw);
    u16 ch = (u16)(vy + vh);
    if (cw > (u16)g_displayWidth && rsxIsScreenFb(g_activeFbId)) cw = (u16)g_displayWidth;
    if (ch > (u16)g_displayHeight && rsxIsScreenFb(g_activeFbId)) ch = (u16)g_displayHeight;
    f32 min = 0.0f;
    f32 max = 1.0f;
    f32 scale[4] = { vw * 0.5f, vh * -0.5f, (max - min) * 0.5f, 0.0f };
    f32 offset[4] = { vx + vw * 0.5f, vy + vh * 0.5f, (max + min) * 0.5f, 0.0f };

    rsxSetViewport(g_gcmCtx, vx, vy, vw, vh, min, max, scale, offset);
    for (int i = 0; i < 8; ++i) {
        rsxSetViewportClip(g_gcmCtx, i, cw, ch);
    }
}

static void rsxApplyBaseState(bool depthTest, bool depthWrite, bool depthDecal, bool blendEnable) {
    if (!g_gcmCtx) {
        return;
    }
    rsxSetColorMask(g_gcmCtx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetColorMaskMrt(g_gcmCtx, 0);
    rsxSetZMinMaxControl(g_gcmCtx, GCM_FALSE, GCM_TRUE, GCM_FALSE);
    rsxSetUserClipPlaneControl(g_gcmCtx,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetShadeModel(g_gcmCtx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetFrontFace(g_gcmCtx, GCM_FRONTFACE_CCW);
    rsxSetFrontPolygonMode(g_gcmCtx, GCM_POLYGON_MODE_FILL);
    rsxSetBackPolygonMode(g_gcmCtx, GCM_POLYGON_MODE_FILL);
    rsxSetStencilTestEnable(g_gcmCtx, GCM_FALSE);
    rsxSetTwoSidedStencilTestEnable(g_gcmCtx, GCM_FALSE);
    rsxSetLogicOpEnable(g_gcmCtx, GCM_FALSE);
    rsxSetDepthBoundsTestEnable(g_gcmCtx, GCM_FALSE);
    rsxSetTwoSideLightEnable(g_gcmCtx, GCM_FALSE);
    rsxSetPolygonSmoothEnable(g_gcmCtx, GCM_FALSE);
    rsxSetDitherEnable(g_gcmCtx, GCM_TRUE);
    rsxSetBlendEnable(g_gcmCtx, blendEnable ? GCM_TRUE : GCM_FALSE);
    if (blendEnable) {
        rsxSetBlendFunc(g_gcmCtx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
        rsxSetBlendEquation(g_gcmCtx, GCM_FUNC_ADD, GCM_FUNC_ADD);
    }
    rsxSetBlendEnableMrt(g_gcmCtx, GCM_FALSE, GCM_FALSE, GCM_FALSE);
    rsxSetBlendOptimization(g_gcmCtx, GCM_TRUE);
    rsxSetPolygonOffsetFillEnable(g_gcmCtx, depthDecal ? GCM_TRUE : GCM_FALSE);
    rsxSetPolygonOffsetLineEnable(g_gcmCtx, GCM_FALSE);
    rsxSetCullFaceEnable(g_gcmCtx, GCM_FALSE);
    rsxSetAlphaTestEnable(g_gcmCtx, GCM_FALSE);
    rsxSetZCullEnable(g_gcmCtx, GCM_FALSE, GCM_FALSE);
    rsxSetDepthTestEnable(g_gcmCtx, (depthTest || depthWrite) ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthFunc(g_gcmCtx, depthTest ? (depthDecal ? GCM_LEQUAL : GCM_LESS) : GCM_ALWAYS);
    rsxSetDepthWriteEnable(g_gcmCtx, depthWrite ? GCM_TRUE : GCM_FALSE);
    rsxSetFrequencyDividerOperation(g_gcmCtx, 0);
    rsxSetRestartIndexEnable(g_gcmCtx, GCM_FALSE);
}

static void rsxProbeFramebuffer(uint32_t frameIdx) {
    if (!g_colorBuffers[g_curFb] || g_displayWidth == 0 || g_displayHeight == 0) {
        return;
    }
    rsxWaitIdle();
    const uint8_t* cbase = (const uint8_t*)g_colorBuffers[g_curFb];
    uint32_t nonBlk = 0;
    uint32_t nonZero = 0;
    uint32_t firstX = 0;
    uint32_t firstY = 0;
    uint32_t firstPx = 0;
    uint32_t totalSamples = 0;
    uint32_t stepX = (g_displayWidth >= 32u) ? (g_displayWidth / 32u) : 1u;
    uint32_t stepY = (g_displayHeight >= 24u) ? (g_displayHeight / 24u) : 1u;
    for (uint32_t y = 0; y < g_displayHeight; y += stepY) {
        const volatile uint32_t* row = (const volatile uint32_t*)(cbase + y * g_colorPitch);
        for (uint32_t x = 0; x < g_displayWidth; x += stepX) {
            uint32_t px = row[x];
            totalSamples++;
            if (px != 0u) nonZero++;
            if ((px & 0x00FFFFFFu) != 0u) {
                if (nonBlk == 0u) {
                    firstX = x;
                    firstY = y;
                    firstPx = px;
                }
                nonBlk++;
            }
        }
    }
    const volatile uint32_t* ctrRow = (const volatile uint32_t*)(cbase + (g_displayHeight / 2u) * g_colorPitch);
    uint32_t ctrPx = ctrRow[g_displayWidth / 2u];
    uint32_t ctrZ = 0;
    if (g_depthBuffer) {
        const volatile uint32_t* dRow = (const volatile uint32_t*)((const uint8_t*)g_depthBuffer + (g_displayHeight / 2u) * g_depthPitch);
        ctrZ = dRow[g_displayWidth / 2u];
    }
    ps3BootTraceFmt("rsx: probe f=%u fb=%u nonblk=%u/%u nz=%u ctr=0x%08x p0=(%u,%u,0x%08x) zc=0x%08x",
                    (unsigned)frameIdx, (unsigned)g_curFb, (unsigned)nonBlk, (unsigned)totalSamples,
                    (unsigned)nonZero, (unsigned)ctrPx, (unsigned)firstX, (unsigned)firstY,
                    (unsigned)firstPx, (unsigned)ctrZ);
}

static void rsxInitShaders(void) {
    u32 vpSize = 0;
    g_f3dVp = (rsxVertexProgram*)f3d_vp_bin;
    rsxVertexProgramGetUCode(g_f3dVp, &g_f3dVpUcode, &vpSize);

    g_f3d1Fp = (rsxFragmentProgram*)f3d1_fp_bin;
    rsxFragmentProgramGetUCode(g_f3d1Fp, &g_f3d1FpUcode, &g_f3d1FpSize);

    g_f3d2Fp = (rsxFragmentProgram*)f3d2_fp_bin;
    rsxFragmentProgramGetUCode(g_f3d2Fp, &g_f3d2FpUcode, &g_f3d2FpSize);

    g_f1Clamp[0]    = rsxFragmentProgramGetConst(g_f3d1Fp, "clamp0");
    g_f1Clamp[1]    = rsxFragmentProgramGetConst(g_f3d1Fp, "clamp1");
    g_f1TexInfo[0]  = rsxFragmentProgramGetConst(g_f3d1Fp, "tex0Info");
    g_f1TexInfo[1]  = rsxFragmentProgramGetConst(g_f3d1Fp, "tex1Info");
    g_f1NoiseP0     = rsxFragmentProgramGetConst(g_f3d1Fp, "noiseP0");
    g_f1NoiseP1     = rsxFragmentProgramGetConst(g_f3d1Fp, "noiseP1");
    g_f1Misc0       = rsxFragmentProgramGetConst(g_f3d1Fp, "miscFlags0");
    g_f1Misc1       = rsxFragmentProgramGetConst(g_f3d1Fp, "miscFlags1");
    g_f1WrapConsts  = rsxFragmentProgramGetConst(g_f3d1Fp, "wrapConsts");
    g_f1AlphaConsts = rsxFragmentProgramGetConst(g_f3d1Fp, "alphaConsts");
    g_f1GrayColor   = rsxFragmentProgramGetConst(g_f3d1Fp, "grayColor");
    for (int i = 0; i < 28; ++i) {
        g_f1Cyc0[i] = rsxFragmentProgramGetConst(g_f3d1Fp, kCyc0Names[i]);
    }

    g_f2Clamp[0]    = rsxFragmentProgramGetConst(g_f3d2Fp, "clamp0");
    g_f2Clamp[1]    = rsxFragmentProgramGetConst(g_f3d2Fp, "clamp1");
    g_f2TexInfo[0]  = rsxFragmentProgramGetConst(g_f3d2Fp, "tex0Info");
    g_f2TexInfo[1]  = rsxFragmentProgramGetConst(g_f3d2Fp, "tex1Info");
    g_f2NoiseP0     = rsxFragmentProgramGetConst(g_f3d2Fp, "noiseP0");
    g_f2NoiseP1     = rsxFragmentProgramGetConst(g_f3d2Fp, "noiseP1");
    g_f2Misc0       = rsxFragmentProgramGetConst(g_f3d2Fp, "miscFlags0");
    g_f2Misc1       = rsxFragmentProgramGetConst(g_f3d2Fp, "miscFlags1");
    g_f2WrapConsts  = rsxFragmentProgramGetConst(g_f3d2Fp, "wrapConsts");
    g_f2AlphaConsts = rsxFragmentProgramGetConst(g_f3d2Fp, "alphaConsts");
    g_f2GrayColor   = rsxFragmentProgramGetConst(g_f3d2Fp, "grayColor");
    for (int i = 0; i < 28; ++i) {
        g_f2Cyc0[i] = rsxFragmentProgramGetConst(g_f3d2Fp, kCyc0Names[i]);
        g_f2Cyc1[i] = rsxFragmentProgramGetConst(g_f3d2Fp, kCyc1Names[i]);
    }
    g_f2Cyc2Flag = rsxFragmentProgramGetConst(g_f3d2Fp, "cyc2Flag");

    g_uiVp = (rsxVertexProgram*)ui_vp_bin;
    rsxVertexProgramGetUCode(g_uiVp, &g_uiVpUcode, &vpSize);
    g_uiVpMvpConst = rsxVertexProgramGetConst(g_uiVp, "mvp");

    g_uiFp = (rsxFragmentProgram*)ui_fp_bin;
    rsxFragmentProgramGetUCode(g_uiFp, &g_uiFpUcode, &g_uiFpSize);
    g_uiFpTexMixConst = rsxFragmentProgramGetConst(g_uiFp, "texMix");

    for (int mode = 0; mode < 2; ++mode) {
        uint32_t allocSz = (g_uiFpSize + 127u) & ~127u;
        if (allocSz < 128u) allocSz = 128u;
        g_uiFpVram[mode] = (uint8_t*)rsxMemalign(128, allocSz);
        if (g_uiFpVram[mode] && g_uiFpSize <= sizeof(g_fpStageBuf)) {
            memcpy(g_fpStageBuf, g_uiFpUcode, g_uiFpSize);
            float mixVal[4] = { mode ? 1.0f : 0.0f, mode ? 0.0f : 1.0f, 0.0f, 0.0f };
            rsxPatchFpConst4(g_fpStageBuf, g_uiFpSize, g_uiFp, g_uiFpTexMixConst, mixVal);
            rsxWriteWords(g_uiFpVram[mode], g_fpStageBuf, g_uiFpSize);
            rsxAddressToOffset(g_uiFpVram[mode], &g_uiFpVramOffset[mode]);
        }
    }

    uint32_t uiCoNum = 0;
    if (g_uiFp && g_uiFpTexMixConst && g_uiFpTexMixConst->index != 0xFFFFFFFFu) {
        rsxConstOffsetTable* co = rsxFragmentProgramGetConstOffsetTable(g_uiFp, g_uiFpTexMixConst->index);
        if (co) uiCoNum = co->num;
    }
    uint32_t f1CycOk = 0;
    for (int i = 0; i < 28; ++i) {
        if (g_f1Cyc0[i] && g_f1Cyc0[i]->index != 0xFFFFFFFFu) {
            rsxConstOffsetTable* co = rsxFragmentProgramGetConstOffsetTable(g_f3d1Fp, g_f1Cyc0[i]->index);
            if (co && co->num > 0) {
                ++f1CycOk;
            }
        }
    }
    ps3BootTraceFmt("shaders: ui=%u f1=%u f2=%u uiMix=%u f1Cyc=%u/28",
                    (unsigned)g_uiFpSize, (unsigned)g_f3d1FpSize, (unsigned)g_f3d2FpSize,
                    (unsigned)uiCoNum, (unsigned)f1CycOk);

    g_whiteTexPtr = (uint32_t*)rsxMemalign(128, 16 * 16 * 4);
    for (int i = 0; i < 16 * 16; ++i) {
        g_whiteTexPtr[i] = 0xFFFFFFFFu;
    }
    rsxAddressToOffset(g_whiteTexPtr, &g_whiteTexOffset);

    g_zeroTexPtr = (uint32_t*)rsxMemalign(128, 16 * 16 * 4);
    if (g_zeroTexPtr) {
        memset(g_zeroTexPtr, 0, 16 * 16 * 4);
        rsxAddressToOffset(g_zeroTexPtr, &g_zeroTexOffset);
    } else {
        g_zeroTexOffset = g_whiteTexOffset;
    }
}

static void rsxGraphicsErrorHandler(const u32 val) {
    static int s_errLogged = 0;
    if (s_errLogged < 4) {
        s_errLogged++;
        ps3BootTraceFmt("rsx: GRAPHICS_ERROR 0x%x", (unsigned)val);
    }
}

void ps3RsxInitContext(void) {
    if (g_rsxReady) {
        return;
    }

    ps3HwLog("boot: rsx init begin");
    sys_mem_addr_t hostAddrEa = 0;
    if (sysMemoryAllocate(RSX_HOST_SIZE, SYS_MEMORY_PAGE_SIZE_1M, &hostAddrEa) == 0 && hostAddrEa != 0) {
        g_hostAddr = (void*)(uintptr_t)hostAddrEa;
    } else {
        g_hostAddr = memalign(1024 * 1024, RSX_HOST_SIZE);
    }
    if (!g_hostAddr) {
        ps3HwLog("boot: rsx host alloc failed");
    }
    if (rsxInit(&g_gcmCtx, RSX_CB_SIZE, RSX_HOST_SIZE, g_hostAddr) != 0 || !g_gcmCtx) {
        ps3HwLog("boot: rsxInit failed");
        return;
    }
    uint32_t* bigFifo = g_hostAddr ? (uint32_t*)((uint8_t*)g_hostAddr + 0x100000u) : NULL;
    uint32_t bigFifoOff = 0;
    if (bigFifo && gcmAddressToOffset(bigFifo, &bigFifoOff) == 0 && g_gcmCtx->current) {
        gcmControlRegister* ctrl = gcmGetControlRegister();
        rsxFlushBuffer(g_gcmCtx);
        uint32_t initOff = 0;
        if (gcmAddressToOffset(g_gcmCtx->current, &initOff) == 0) {
            uint32_t waits0 = 0;
            while (ctrl->get != initOff && ++waits0 < 50000u) {
                usleep(10);
            }
            if (ctrl->get == initOff) {
                *(volatile uint32_t*)g_gcmCtx->current = 0x20000000u | bigFifoOff;
                __asm__ __volatile__("sync" ::: "memory");
                ctrl->put = bigFifoOff;
                __asm__ __volatile__("eieio" ::: "memory");
                uint32_t waits1 = 0;
                while (ctrl->get != bigFifoOff && ++waits1 < 50000u) {
                    usleep(10);
                }
                if (ctrl->get == bigFifoOff) {
                    rsxSetCurrentBuffer(&g_gcmCtx, bigFifo, RSX_CB_SIZE);
                }
            }
        }
    }
    g_fifoBeginValid = (gcmAddressToOffset(g_gcmCtx->begin, &g_fifoBeginOffset) == 0) ? 1 : 0;
    ps3BootTraceFmt("rsx: ctx beg=%p end=%p cur=%p begOff=0x%x cb=%u",
                    g_gcmCtx->begin, g_gcmCtx->end, g_gcmCtx->current,
                    (unsigned)g_fifoBeginOffset,
                    (unsigned)((uintptr_t)g_gcmCtx->end - (uintptr_t)g_gcmCtx->begin));
    ps3HwLog("boot: gcm context ready");

    videoState state;
    videoGetState(0, 0, &state);

    videoResolution res;
    videoGetResolution(state.displayMode.resolution, &res);
    u8 targetResId = state.displayMode.resolution;
    if ((res.width > 1280u || res.height > 720u) &&
        videoGetResolutionAvailability(0, VIDEO_RESOLUTION_720, state.displayMode.aspect, 0) == 1) {
        videoResolution res720;
        memset(&res720, 0, sizeof(res720));
        if (videoGetResolution(VIDEO_RESOLUTION_720, &res720) == 0 && res720.width > 0 && res720.height > 0) {
            targetResId = VIDEO_RESOLUTION_720;
            res = res720;
        }
    }
    g_displayWidth = res.width;
    g_displayHeight = res.height;
    if (g_displayWidth == 0 || g_displayHeight == 0) {
        g_displayWidth = 1280;
        g_displayHeight = 720;
    }
    ps3HwLog("boot: display %ux%u (resId=%u)", (unsigned)g_displayWidth, (unsigned)g_displayHeight, (unsigned)targetResId);
    g_vpW = (int)g_displayWidth;
    g_vpH = (int)g_displayHeight;

    videoConfiguration vconfig;
    memset(&vconfig, 0, sizeof(vconfig));
    vconfig.resolution = targetResId;
    vconfig.format = VIDEO_BUFFER_FORMAT_XRGB;
    vconfig.pitch = g_displayWidth * sizeof(u32);
    vconfig.aspect = state.displayMode.aspect;
    s32 vcRet = videoConfigure(0, &vconfig, NULL, 0);
    if (vcRet != 0 && targetResId != state.displayMode.resolution) {
        videoGetResolution(state.displayMode.resolution, &res);
        if (res.width > 0 && res.height > 0) {
            g_displayWidth = res.width;
            g_displayHeight = res.height;
            g_vpW = (int)g_displayWidth;
            g_vpH = (int)g_displayHeight;
            vconfig.resolution = state.displayMode.resolution;
            vconfig.pitch = g_displayWidth * sizeof(u32);
            vcRet = videoConfigure(0, &vconfig, NULL, 0);
        }
    }
    for (int w = 0; w < 50; ++w) {
        videoGetState(0, 0, &state);
        if (state.state != VIDEO_STATE_BUSY) {
            break;
        }
        usleep(10000);
    }

    gcmSetFlipMode(GCM_FLIP_VSYNC);
    gcmSetGraphicsHandler(rsxGraphicsErrorHandler);

    g_colorPitch = g_displayWidth * sizeof(u32);
    g_depthPitch = (g_displayWidth * sizeof(u32) + 63u) & ~63u;

    s32 dbRet[2] = { -1, -1 };
    for (int i = 0; i < 2; ++i) {
        g_colorBuffers[i] = rsxMemalign(64, g_displayHeight * g_colorPitch);
        if (!g_colorBuffers[i] || rsxAddressToOffset(g_colorBuffers[i], &g_colorOffsets[i]) != 0) {
            ps3BootTraceFmt("rsx: colorBuffer[%d] alloc/offset failed (%p)", i, g_colorBuffers[i]);
            return;
        }
        memset(g_colorBuffers[i], 0, g_displayHeight * g_colorPitch);
        dbRet[i] = gcmSetDisplayBuffer(i, g_colorOffsets[i], g_colorPitch, g_displayWidth, g_displayHeight);
    }

    u32 depthSize = g_displayHeight * g_depthPitch;
    g_depthBuffer = rsxMemalign(64, depthSize);
    if (!g_depthBuffer || rsxAddressToOffset(g_depthBuffer, &g_depthOffset) != 0) {
        ps3BootTraceFmt("rsx: depthBuffer alloc/offset failed (%p)", g_depthBuffer);
        return;
    }
    memset(g_depthBuffer, 0, depthSize);
    ps3BootTraceFmt("rsx: disp off=[0x%x,0x%x] pitch=%u zPitch=%u zOff=0x%x vc=%d st=%u db=(%d,%d)",
                    (unsigned)g_colorOffsets[0], (unsigned)g_colorOffsets[1],
                    (unsigned)g_colorPitch, (unsigned)g_depthPitch, (unsigned)g_depthOffset,
                    (int)vcRet, (unsigned)state.state, (int)dbRet[0], (int)dbRet[1]);

    for (int i = 0; i < 2; ++i) {
        g_vtxPool[i] = (uint8_t*)rsxMemalign(128, RSX_VTX_POOL_SIZE);
        g_uiPool[i] = (uint8_t*)rsxMemalign(128, RSX_UI_POOL_SIZE);
        g_fpPool[i] = (uint8_t*)rsxMemalign(128, RSX_FP_POOL_SIZE);
        if (!g_vtxPool[i] || !g_uiPool[i] || !g_fpPool[i] ||
            rsxAddressToOffset(g_vtxPool[i], &g_vtxPoolBaseOffset[i]) != 0 ||
            rsxAddressToOffset(g_uiPool[i], &g_uiPoolBaseOffset[i]) != 0 ||
            rsxAddressToOffset(g_fpPool[i], &g_fpPoolBaseOffset[i]) != 0) {
            ps3BootTraceFmt("rsx: pool[%d] alloc failed v=%p u=%p f=%p", i, g_vtxPool[i], g_uiPool[i], g_fpPool[i]);
            return;
        }
    }

    g_frameLabel = gcmGetLabelAddress(RSX_FRAME_LABEL_ID);
    *g_frameLabel = 0;
    g_frameCount = 0;
    g_deferredFreeCount = 0;

    memset(g_textures, 0, sizeof(g_textures));
    g_numTextures = 1;

    RsxFramebuffer mainFb;
    memset(&mainFb, 0, sizeof(mainFb));
    mainFb.width = g_displayWidth;
    mainFb.height = g_displayHeight;
    mainFb.pitch = g_colorPitch;
    g_framebuffers.clear();
    g_framebuffers.push_back(mainFb);

    rsxInitShaders();
    ps3BootTraceFmt("rsx: pools v=[0x%x,0x%x] u=[0x%x,0x%x] f=[0x%x,0x%x] ufp=[0x%x,0x%x] wt=0x%x",
                    (unsigned)g_vtxPoolBaseOffset[0], (unsigned)g_vtxPoolBaseOffset[1],
                    (unsigned)g_uiPoolBaseOffset[0], (unsigned)g_uiPoolBaseOffset[1],
                    (unsigned)g_fpPoolBaseOffset[0], (unsigned)g_fpPoolBaseOffset[1],
                    (unsigned)g_uiFpVramOffset[0], (unsigned)g_uiFpVramOffset[1],
                    (unsigned)g_whiteTexOffset);
    ps3HwLog("boot: shaders ready");

    const Ps3UserConfig* cfg = ps3ConfigGet();
    g_overscanPct = cfg->overscanPercent;
    g_vsyncEnabled = cfg->vsyncEnabled;
    if (cfg->texFilter == 0) g_filterMode = Fast::FILTER_THREE_POINT;
    else if (cfg->texFilter == 1) g_filterMode = Fast::FILTER_LINEAR;
    else g_filterMode = Fast::FILTER_NONE;

    rsxApplyBaseState(false, false, false, false);
    g_curFb = 0;
    rsxBindScreenSurface();
    rsxApplyViewport(0, 0, (int)g_displayWidth, (int)g_displayHeight);
    rsxSetScissor(g_gcmCtx, 0, 0, g_displayWidth, g_displayHeight);
    rsxSetClearColor(g_gcmCtx, 0xFF000000);
    rsxSetClearDepthStencil(g_gcmCtx, 0xFFFFFF00);
    rsxClearSurface(g_gcmCtx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_Z | GCM_CLEAR_S);

    gcmResetFlipStatus();
    s32 flip0Ret = gcmSetFlip(g_gcmCtx, 0);
    rsxFlushBuffer(g_gcmCtx);
    gcmSetWaitFlip(g_gcmCtx);
    rsxWaitIdle();
    ps3BootTraceFmt("rsx: initial flip0=%d", (int)flip0Ret);
    g_curFb = 1;
    g_rsxReady = 1;
    ps3FontInit();
    ps3HwLog("boot: rsx ready");
}

static void rsxInvalidateTexUnitCache(void) {
    g_texUnitCache[0].valid = 0;
    g_texUnitCache[1].valid = 0;
}

static void rsxWaitForPrevFrameLabel(void) {
    if (g_frameCount > 1u && !g_bufWaitDone && g_frameLabel) {
        uint32_t waitTarget = g_frameCount - 1u;
        uint32_t labelWaits = 0;
        if ((int32_t)(*g_frameLabel - waitTarget) < 0) {
            ps3WdSet(47, g_frameCount, waitTarget, "RSX_LabelWait");
        }
        while ((int32_t)(*g_frameLabel - waitTarget) < 0) {
            if (++labelWaits > 5000u) {
                g_toLbl++;
                break;
            }
            if (labelWaits >= 256u) {
                usleep(50);
            }
        }
    }
    g_bufWaitDone = 1;
}

void ps3RsxFlipNow(void) {
    if (!g_rsxReady) {
        return;
    }
    g_frameCount++;
    ps3WdBeat(g_frameCount);
    ps3WdSet(42, g_frameCount, g_curFb, "RSX_FlipNow");
    int traceFirst = (g_frameCount <= 3);
    uint64_t flipEnterUs = rsxGetTimeUs();
    ps3RsxEnsureFifoSpace(4096);
    if (traceFirst) ps3BootTraceFmt("rsx: flip%u label+flush", (unsigned)g_frameCount);
    rsxSetWriteBackendLabel(g_gcmCtx, RSX_FRAME_LABEL_ID, g_frameCount);
    rsxFlushBuffer(g_gcmCtx);
    if (traceFirst) ps3BootTraceFmt("rsx: flip%u wait status", (unsigned)g_frameCount);
    uint32_t flipWaits = 0;
    if (gcmGetFlipStatus() != 0) {
        ps3WdSet(48, g_frameCount, g_curFb, "RSX_FlipStatus");
    }
    while (gcmGetFlipStatus() != 0) {
        if ((flipWaits & 63u) == 0) {
            ps3HwPollSysutilOnly();
            if (ps3HwShouldQuit()) {
                break;
            }
        }
        if (++flipWaits > 5000u) {
            g_toFlip++;
            break;
        }
        if (flipWaits >= 128u) {
            usleep(50);
        }
    }
    if (g_frameCount == 1u || g_frameCount == 30u || g_frameCount == 120u || g_frameCount == 180u) {
        rsxProbeFramebuffer(g_frameCount);
    }
    ps3RsxEnsureFifoSpace(8192);
    if (traceFirst) ps3BootTraceFmt("rsx: flip%u gcmSetFlip fb=%u waits=%u", (unsigned)g_frameCount, (unsigned)g_curFb, (unsigned)flipWaits);
    gcmResetFlipStatus();
    if (gcmSetFlip(g_gcmCtx, g_curFb) == 0) {
        rsxFlushBuffer(g_gcmCtx);
        gcmSetWaitFlip(g_gcmCtx);
    } else {
        g_flipErr++;
    }
    uint64_t flipDoneUs = rsxGetTimeUs();
    uint64_t flipDurUs = flipDoneUs - flipEnterUs;
    g_perfWindowFlipUs += flipDurUs;
    uint32_t wdMs = 0, wdF = 0, wdSt = 0, wdA = 0, wdB = 0;
    char wdName[48];
    wdName[0] = '\0';
    int hasWdStall = ps3WdPopLastStall(&wdMs, &wdF, &wdSt, &wdA, &wdB, wdName, sizeof(wdName));
    if (g_frameCount > 120u && g_prevFlipDoneUs != 0ULL) {
        uint64_t dtUs = flipDoneUs - g_prevFlipDoneUs;
        int tfps = ps3ConfigGet()->targetFps;
        uint64_t spikeThreshUs = (tfps >= 55) ? 42000ULL : ((tfps >= 28) ? 55000ULL : 75000ULL);
        if (dtUs >= spikeThreshUs) {
            RsxSpikeEntry& s = g_spikeRing[g_spikeTotal & 31u];
            s.frame = g_frameCount;
            s.deltaUs = (uint32_t)((dtUs > 9999999ULL) ? 9999999ULL : dtUs);
            s.cpuUs = g_curFrameCpuUs;
            s.flipUs = (uint32_t)((flipDurUs > 9999999ULL) ? 9999999ULL : flipDurUs);
            s.draws = g_drawsThisFrame;
            s.stage = wdSt;
            s.texUp = (uint16_t)(g_curFrameTexUp > 65535u ? 65535u : g_curFrameTexUp);
            s.wraps = (uint16_t)(g_fifoWraps & 0xFFFFu);
            s.vtxWraps = (uint16_t)(g_vtxWrapCount & 0xFFFFu);
            s.fpWraps = (uint16_t)(g_fpWrapCount & 0xFFFFu);
            snprintf(s.name, sizeof(s.name), "%s", wdName[0] ? wdName : "Frame");
            g_spikeTotal++;
        }
        if ((hasWdStall && wdMs >= 180u) || dtUs >= 180000ULL) {
            static int s_stallLogCount = 0;
            if (s_stallLogCount < 24) {
                s_stallLogCount++;
                uint32_t dispMs = hasWdStall ? wdMs : (uint32_t)(dtUs / 1000ULL);
                char msg[192];
                snprintf(msg, sizeof(msg),
                         "stall#%d ms=%u f=%u st=%u(%s) cpu=%ums flip=%ums dr=%u tex=%u to=%u/%u/%u/%u/%u",
                         s_stallLogCount, (unsigned)dispMs,
                         (unsigned)(hasWdStall ? wdF : g_frameCount),
                         (unsigned)wdSt, wdName[0] ? wdName : "Flip",
                         (unsigned)(g_curFrameCpuUs / 1000u), (unsigned)(flipDurUs / 1000ULL),
                         (unsigned)g_drawsThisFrame, (unsigned)g_curFrameTexUp,
                         (unsigned)g_toFifo, (unsigned)g_toLbl, (unsigned)g_toFlip,
                         (unsigned)g_toIdle, (unsigned)g_flipErr);
                ps3BootTrace(msg);
                rsxAppendUsbLog(msg);
            }
        }
    } else if (hasWdStall && wdMs >= 180u) {
        static int s_initStallLogs = 0;
        if (s_initStallLogs < 12) {
            s_initStallLogs++;
            char msg[192];
            snprintf(msg, sizeof(msg),
                     "stall_init#%d ms=%u f=%u st=%u(%s) to=%u/%u/%u/%u/%u",
                     s_initStallLogs, (unsigned)wdMs, (unsigned)wdF,
                     (unsigned)wdSt, wdName[0] ? wdName : "Init",
                     (unsigned)g_toFifo, (unsigned)g_toLbl, (unsigned)g_toFlip,
                     (unsigned)g_toIdle, (unsigned)g_flipErr);
            ps3BootTrace(msg);
            rsxAppendUsbLog(msg);
        }
    }
    g_prevFlipDoneUs = flipDoneUs;
    ps3WdSet(49, g_frameCount, flipWaits, "RSX_FlipDone");
    g_curFb ^= 1;
    g_bufWaitDone = 0;
    if (!g_inGameStartFrame) {
        rsxWaitForPrevFrameLabel();
    }
    rsxCollectDeferredFrees(0);
    uint32_t frameDraws = g_drawsThisFrame;
    g_vtxPoolPos = 0;
    g_uiPoolPos = 0;
    g_fpPoolPos = 0;
    g_drawsThisFrame = 0;

    uint64_t nowUs = rsxGetTimeUs();
    if (g_perfWindowStartUs == 0) {
        g_perfWindowStartUs = nowUs;
    }
    g_perfWindowFrames++;
    g_perfWindowDraws += frameDraws;
    uint64_t elapsedUs = nowUs - g_perfWindowStartUs;
    if (g_frameCount <= 360u && (g_perfWindowFrames >= 30u || (traceFirst && g_frameCount == 3u))) {
        uint32_t fpsX10 = (elapsedUs > 0) ? (uint32_t)(((uint64_t)g_perfWindowFrames * 10000000ULL) / elapsedUs) : 0u;
        uint32_t avgMsX10 = (g_perfWindowFrames > 0) ? (uint32_t)((elapsedUs / 100ULL) / g_perfWindowFrames) : 0u;
        uint32_t avgDraws = (g_perfWindowFrames > 0) ? (g_perfWindowDraws / g_perfWindowFrames) : frameDraws;
        uint32_t cpuMsX10 = (g_perfWindowFrames > 0) ? (uint32_t)((g_perfWindowCpuUs / 100ULL) / g_perfWindowFrames) : 0u;
        uint32_t flipMsX10 = (g_perfWindowFrames > 0) ? (uint32_t)((g_perfWindowFlipUs / 100ULL) / g_perfWindowFrames) : 0u;
        uint32_t avgVerts = (g_perfWindowFrames > 0) ? (g_perfWindowVerts / g_perfWindowFrames) : 0u;
        uint32_t avgTexUp = (g_perfWindowFrames > 0) ? (g_perfWindowTexUp / g_perfWindowFrames) : 0u;
        unsigned long long availKb = 0, sbrkUsed = 0, sbrkTot = 0;
        ps3BootQueryMem(NULL, &availKb, &sbrkUsed, &sbrkTot);
        ps3BootTraceFmt("rsx: perf f=%u fps=%u.%u avgMs=%u.%u cpu=%u.%u flip=%u.%u draws=%u verts=%u texUp=%u spec=%u fb=%u wraps=%u sh=%u sbrk=%llu/%llu",
                        (unsigned)g_frameCount,
                        (unsigned)(fpsX10 / 10u), (unsigned)(fpsX10 % 10u),
                        (unsigned)(avgMsX10 / 10u), (unsigned)(avgMsX10 % 10u),
                        (unsigned)(cpuMsX10 / 10u), (unsigned)(cpuMsX10 % 10u),
                        (unsigned)(flipMsX10 / 10u), (unsigned)(flipMsX10 % 10u),
                        (unsigned)avgDraws, (unsigned)avgVerts, (unsigned)avgTexUp,
                        (unsigned)g_specDraws, (unsigned)g_fallbackDraws,
                        (unsigned)g_fifoWraps, (unsigned)g_shaderPool.size(),
                        sbrkUsed, sbrkTot);
        g_perfWindowStartUs = nowUs;
        g_perfWindowFrames = 0;
        g_perfWindowDraws = 0;
        g_perfWindowVerts = 0;
        g_perfWindowTexUp = 0;
        g_perfWindowCpuUs = 0;
        g_perfWindowFlipUs = 0;
        g_specDraws = 0;
        g_fallbackDraws = 0;
    }
    if (traceFirst) {
        ps3BootTraceFmt("rsx: flip%u done draws=%u label=%u ref=0x%x",
                        (unsigned)g_frameCount, (unsigned)frameDraws,
                        g_frameLabel ? (unsigned)*g_frameLabel : 0u,
                        (unsigned)gcmGetControlRegister()->ref);
    }
}

extern "C" uint32_t ps3RsxGetWidth(void) {
    return g_displayWidth;
}

extern "C" uint32_t ps3RsxGetHeight(void) {
    return g_displayHeight;
}

extern "C" void ps3RsxSetVsync(int enabled) {
    g_vsyncEnabled = enabled ? 1 : 0;
    if (g_rsxReady) {
        gcmSetFlipMode(g_vsyncEnabled ? GCM_FLIP_VSYNC : GCM_FLIP_HSYNC);
    }
}

extern "C" void ps3RsxSetOverscanPercent(int pct) {
    if (pct < 85) pct = 85;
    if (pct > 100) pct = 100;
    g_overscanPct = pct;
}

extern "C" void ps3RsxSetTexFilterOverride(int mode) {
    if (mode == 0) g_filterMode = Fast::FILTER_THREE_POINT;
    else if (mode == 1) g_filterMode = Fast::FILTER_LINEAR;
    else g_filterMode = Fast::FILTER_NONE;
    rsxInvalidateTexUnitCache();
}

extern "C" uint32_t ps3RsxUploadRgbaTexture(const uint8_t* rgba, uint16_t w, uint16_t h, uint32_t* outPitch) {
    ps3RsxInitContext();
    uint32_t pitch = ((uint32_t)w * 4u + 63u) & ~63u;
    uint32_t* ptr = (uint32_t*)rsxMemalign(128, (uint32_t)h * pitch);
    if (!ptr) {
        if (outPitch) *outPitch = 64;
        return g_whiteTexOffset;
    }
    uint32_t rowBytes = (uint32_t)w * 4u;
    for (uint16_t y = 0; y < h; ++y) {
        uint8_t* dstRow = (uint8_t*)ptr + (uint32_t)y * pitch;
        const uint8_t* srcRow = rgba + ((uint32_t)y * rowBytes);
        rsxWriteWords(dstRow, srcRow, rowBytes);
    }
    ps3RsxEnsureFifoSpace(4096);
    rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
    uint32_t offset = 0;
    rsxAddressToOffset(ptr, &offset);
    if (outPitch) *outPitch = pitch;
    return offset;
}

static void rsxSetupUiPipeline(void) {
    ps3RsxEnsureFifoSpace(4096);
    rsxApplyBaseState(false, false, false, true);
    rsxApplyViewport(0, 0, (int)g_displayWidth, (int)g_displayHeight);
    rsxSetScissor(g_gcmCtx, 0, 0, g_displayWidth, g_displayHeight);
    rsxSetBlendFunc(g_gcmCtx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
    rsxSetBlendEquation(g_gcmCtx, GCM_FUNC_ADD, GCM_FUNC_ADD);

    rsxLoadVertexProgram(g_gcmCtx, g_uiVp, g_uiVpUcode);
    g_loadedVpKind = 2;
    g_boundAttrMask = 0xFFFFu;
    rsxInvalidateTexUnitCache();
    float w = (float)g_displayWidth;
    float h = (float)g_displayHeight;
    alignas(16) float mvp[4][4] = {
        { 2.0f / w,  0.0f,     0.0f, -1.0f },
        { 0.0f,     -2.0f / h, 0.0f,  1.0f },
        { 0.0f,      0.0f,     1.0f,  0.0f },
        { 0.0f,      0.0f,     0.0f,  1.0f }
    };
    if (g_uiVpMvpConst) {
        rsxLoadVertexProgramParameterBlock(g_gcmCtx, g_uiVp->const_start + g_uiVpMvpConst->index, 4, (const float*)mvp);
    }
    for (int attr = 1; attr < 16; ++attr) {
        if (attr != 3 && attr != 8) {
            rsxBindVertexArrayAttrib(g_gcmCtx, attr, 0, 0, 0, 0, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        }
    }
}

extern "C" void ps3RsxBeginOverlay(void) {
    ps3RsxInitContext();
    rsxSetupUiPipeline();
}

extern "C" void ps3RsxEndOverlay(void) {
    ps3RsxEnsureFifoSpace(4096);
    rsxSetScissor(g_gcmCtx, 0, 0, g_displayWidth, g_displayHeight);
}

extern "C" void ps3RsxBeginUiFrame(uint32_t clearColorArgb) {
    ps3RsxInitContext();
    if (!g_rsxReady || !g_gcmCtx) {
        return;
    }
    g_inGameStartFrame = 0;
    rsxWaitForPrevFrameLabel();
    ps3RsxEnsureFifoSpace(8192);
    static int s_uiBeginOnce = 0;
    int tr = !s_uiBeginOnce;
    if (tr) ps3BootTrace("ui: begin frame surf");
    rsxBindScreenSurface();
    if (tr) ps3BootTrace("ui: setup pipe");
    rsxSetupUiPipeline();
    if (tr) ps3BootTrace("ui: clear surf");
    rsxSetClearColor(g_gcmCtx, clearColorArgb);
    rsxSetClearDepthStencil(g_gcmCtx, 0xFFFFFF00);
    rsxClearSurface(g_gcmCtx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_Z | GCM_CLEAR_S);
    if (tr) {
        ps3BootTrace("ui: begin frame ok");
        s_uiBeginOnce = 1;
    }
}

extern "C" void ps3RsxEndUiFrame(void) {
    static int s_uiEndOnce = 0;
    int tr = !s_uiEndOnce;
    if (tr) {
        ps3BootTrace("ui: end frame -> flip");
        s_uiEndOnce = 1;
    }
    ps3RsxFlipNow();
}

static void rsxBindUiTexture(uint32_t texOffset, uint16_t texW, uint16_t texH, uint32_t texPitch, int useTexture, int isFbTex, int isSwizzled = 0) {
    int mode = useTexture ? 1 : 0;
    g_fpCache.valid = 0;

    if (g_uiFpVramOffset[mode] != 0) {
        rsxLoadFragmentProgramLocation(g_gcmCtx, g_uiFp, g_uiFpVramOffset[mode], GCM_LOCATION_RSX);
    }

    gcmTexture tex;
    memset(&tex, 0, sizeof(tex));
    int swz = (useTexture && isSwizzled && !isFbTex) ? 1 : 0;
    tex.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | (swz ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN);
    tex.mipmap = 1;
    tex.dimension = GCM_TEXTURE_DIMS_2D;
    tex.cubemap = GCM_FALSE;
    tex.remap = (useTexture && isFbTex) ? RSX_REMAP_XRGB : RSX_REMAP_RGBA;
    tex.width = useTexture ? texW : 16;
    tex.height = useTexture ? texH : 16;
    tex.depth = 1;
    tex.location = GCM_LOCATION_RSX;
    tex.pitch = useTexture ? (swz ? 0 : texPitch) : 64;
    tex.offset = useTexture ? texOffset : g_whiteTexOffset;

    rsxLoadTexture(g_gcmCtx, 0, &tex);
    rsxTextureControl(g_gcmCtx, 0, GCM_TRUE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(g_gcmCtx, 0, 0, GCM_TEXTURE_LINEAR, GCM_TEXTURE_LINEAR, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(g_gcmCtx, 0, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE, GCM_TEXTURE_CLAMP_TO_EDGE,
                       0, GCM_TEXTURE_ZFUNC_NEVER, 0);
}

extern "C" void ps3RsxDrawQuadUv(float x0, float y0, float x1, float y1,
                                 float u0, float v0, float u1, float v1,
                                 uint32_t argb, uint32_t rsxTexOffset,
                                 uint16_t texW, uint16_t texH, uint32_t texPitch) {
    if (!g_rsxReady || !g_gcmCtx) {
        return;
    }
    ps3RsxEnsureFifoSpace(4096);
    uint32_t bytesNeeded = 6 * sizeof(UiVertex);
    uint32_t alignedPos = (g_uiPoolPos + 63u) & ~63u;
    if (alignedPos + bytesNeeded > RSX_UI_POOL_SIZE) {
        rsxWaitIdle();
        alignedPos = 0;
    }
    uint32_t vtxOffset = g_uiPoolBaseOffset[g_curFb] + alignedPos;
    g_uiPoolPos = alignedPos + bytesNeeded;

    uint8_t a = (uint8_t)((argb >> 24) & 0xFF);
    uint8_t r = (uint8_t)((argb >> 16) & 0xFF);
    uint8_t g = (uint8_t)((argb >> 8) & 0xFF);
    uint8_t b = (uint8_t)(argb & 0xFF);

    UiVertex lv[6];
    lv[0] = { x0, y0, 0.0f, 1.0f, u0, v0, r, g, b, a };
    lv[1] = { x1, y0, 0.0f, 1.0f, u1, v0, r, g, b, a };
    lv[2] = { x1, y1, 0.0f, 1.0f, u1, v1, r, g, b, a };
    lv[3] = { x0, y0, 0.0f, 1.0f, u0, v0, r, g, b, a };
    lv[4] = { x1, y1, 0.0f, 1.0f, u1, v1, r, g, b, a };
    lv[5] = { x0, y1, 0.0f, 1.0f, u0, v1, r, g, b, a };
    rsxWriteWords(g_uiPool[g_curFb] + alignedPos, lv, bytesNeeded);
    rsxInvalidateVertexCache(g_gcmCtx);

    rsxBindVertexArrayAttrib(g_gcmCtx, 0, 0, vtxOffset + 0, sizeof(UiVertex), 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(g_gcmCtx, 8, 0, vtxOffset + 16, sizeof(UiVertex), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    rsxBindVertexArrayAttrib(g_gcmCtx, 3, 0, vtxOffset + 24, sizeof(UiVertex), 4, GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_RSX);

    int useTex = (rsxTexOffset != 0 && texW > 0 && texH > 0) ? 1 : 0;
    static int s_uiQuadOnce = 0;
    static int s_uiTexOnce = 0;
    int tr = !s_uiQuadOnce || (useTex && !s_uiTexOnce);
    if (tr) ps3BootTraceFmt("ui: quad bind useTex=%d off=0x%x fpSz=%u", useTex, (unsigned)rsxTexOffset, (unsigned)g_uiFpSize);
    rsxBindUiTexture(rsxTexOffset, texW, texH, texPitch, useTex, 0);
    if (tr) ps3BootTrace("ui: quad draw");
    rsxDrawVertexArray(g_gcmCtx, GCM_TYPE_TRIANGLES, 0, 6);
    if (tr) {
        ps3BootTrace("ui: quad done");
        s_uiQuadOnce = 1;
        if (useTex) s_uiTexOnce = 1;
    }
}

extern "C" void ps3RsxDrawRect(float x, float y, float w, float h, uint32_t argb) {
    ps3RsxDrawQuadUv(x, y, x + w, y + h, 0.0f, 0.0f, 1.0f, 1.0f, argb, 0, 0, 0, 0);
}

void ps3RsxRenderImGuiDrawData(ImDrawData* drawData) {
    if (!drawData || drawData->CmdListsCount == 0 || !g_rsxReady) {
        return;
    }

    int fbWidth = (int)(drawData->DisplaySize.x * drawData->FramebufferScale.x);
    int fbHeight = (int)(drawData->DisplaySize.y * drawData->FramebufferScale.y);
    if (fbWidth <= 0 || fbHeight <= 0) {
        return;
    }

    ImVec2 clipOff = drawData->DisplayPos;
    ImVec2 clipScale = drawData->FramebufferScale;
    bool hasVisibleCmd = false;
    for (int n = 0; n < drawData->CmdListsCount && !hasVisibleCmd; ++n) {
        const ImDrawList* cmdList = drawData->CmdLists[n];
        for (int cmdIdx = 0; cmdIdx < cmdList->CmdBuffer.Size; ++cmdIdx) {
            const ImDrawCmd* pcmd = &cmdList->CmdBuffer[cmdIdx];
            if (pcmd->UserCallback != NULL) {
                hasVisibleCmd = true;
                break;
            }
            if (pcmd->ElemCount > 0) {
                float x0 = (pcmd->ClipRect.x - clipOff.x) * clipScale.x;
                float y0 = (pcmd->ClipRect.y - clipOff.y) * clipScale.y;
                float x1 = (pcmd->ClipRect.z - clipOff.x) * clipScale.x;
                float y1 = (pcmd->ClipRect.w - clipOff.y) * clipScale.y;
                if (x0 < 0.0f) x0 = 0.0f;
                if (y0 < 0.0f) y0 = 0.0f;
                if (x1 > (float)g_displayWidth) x1 = (float)g_displayWidth;
                if (y1 > (float)g_displayHeight) y1 = (float)g_displayHeight;
                if (x1 > x0 && y1 > y0) {
                    hasVisibleCmd = true;
                    break;
                }
            }
        }
    }
    if (!hasVisibleCmd) {
        return;
    }

    static int s_imguiOnce = 0;
    if (!s_imguiOnce) {
        s_imguiOnce = 1;
        ps3BootTraceFmt("rsx: first imgui draw lists=%d vtx=%d idx=%d",
                        drawData->CmdListsCount, drawData->TotalVtxCount, drawData->TotalIdxCount);
    }

    rsxSetupUiPipeline();

    for (int n = 0; n < drawData->CmdListsCount; ++n) {
        const ImDrawList* cmdList = drawData->CmdLists[n];
        const ImDrawVert* vtxSrc = cmdList->VtxBuffer.Data;
        const ImDrawIdx* idxSrc = cmdList->IdxBuffer.Data;

        for (int cmdIdx = 0; cmdIdx < cmdList->CmdBuffer.Size; ++cmdIdx) {
            ps3RsxEnsureFifoSpace(4096);
            const ImDrawCmd* pcmd = &cmdList->CmdBuffer[cmdIdx];
            if (pcmd->UserCallback != NULL) {
                if (pcmd->UserCallback != ImDrawCallback_ResetRenderState) {
                    pcmd->UserCallback(cmdList, pcmd);
                }
                rsxSetupUiPipeline();
                continue;
            }

            float cMinX = (pcmd->ClipRect.x - clipOff.x) * clipScale.x;
            float cMinY = (pcmd->ClipRect.y - clipOff.y) * clipScale.y;
            float cMaxX = (pcmd->ClipRect.z - clipOff.x) * clipScale.x;
            float cMaxY = (pcmd->ClipRect.w - clipOff.y) * clipScale.y;

            if (cMinX < 0.0f) cMinX = 0.0f;
            if (cMinY < 0.0f) cMinY = 0.0f;
            if (cMaxX > (float)g_displayWidth) cMaxX = (float)g_displayWidth;
            if (cMaxY > (float)g_displayHeight) cMaxY = (float)g_displayHeight;
            if (cMaxX <= cMinX || cMaxY <= cMinY) {
                continue;
            }

            uint32_t elemCount = pcmd->ElemCount;
            if (elemCount == 0) {
                continue;
            }

            uint32_t bytesNeeded = elemCount * sizeof(UiVertex);
            uint32_t alignedPos = (g_uiPoolPos + 63u) & ~63u;
            if (alignedPos + bytesNeeded > RSX_UI_POOL_SIZE) {
                rsxWaitIdle();
                alignedPos = 0;
            }
            volatile uint32_t* dstWords = (volatile uint32_t*)(g_uiPool[g_curFb] + alignedPos);
            uint32_t vtxOffset = g_uiPoolBaseOffset[g_curFb] + alignedPos;
            g_uiPoolPos = alignedPos + bytesNeeded;

            const ImDrawIdx* idxPtr = idxSrc + pcmd->IdxOffset;
            for (uint32_t i = 0; i < elemCount; ++i) {
                const ImDrawVert& sv = vtxSrc[idxPtr[i] + pcmd->VtxOffset];
                uint32_t col = sv.col;
                uint8_t r = (uint8_t)((col >> IM_COL32_R_SHIFT) & 0xFF);
                uint8_t g = (uint8_t)((col >> IM_COL32_G_SHIFT) & 0xFF);
                uint8_t b = (uint8_t)((col >> IM_COL32_B_SHIFT) & 0xFF);
                uint8_t a = (uint8_t)((col >> IM_COL32_A_SHIFT) & 0xFF);
                UiVertex lv = { sv.pos.x, sv.pos.y, 0.0f, 1.0f, sv.uv.x, sv.uv.y, r, g, b, a };
                const uint32_t* srcWords = (const uint32_t*)&lv;
                for (uint32_t w = 0; w < 7; ++w) {
                    dstWords[w] = srcWords[w];
                }
                dstWords += 7;
            }
            __asm__ __volatile__("eieio" ::: "memory");

            rsxSetScissor(g_gcmCtx, (u16)cMinX, (u16)cMinY, (u16)(cMaxX - cMinX), (u16)(cMaxY - cMinY));
            rsxInvalidateVertexCache(g_gcmCtx);

            rsxBindVertexArrayAttrib(g_gcmCtx, 0, 0, vtxOffset + 0, sizeof(UiVertex), 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_gcmCtx, 8, 0, vtxOffset + 16, sizeof(UiVertex), 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            rsxBindVertexArrayAttrib(g_gcmCtx, 3, 0, vtxOffset + 24, sizeof(UiVertex), 4, GCM_VERTEX_DATA_TYPE_U8, GCM_LOCATION_RSX);

            uint32_t texId = (uint32_t)(uintptr_t)pcmd->GetTexID();
            static int s_imguiCmdOnce = 0;
            if (!s_imguiCmdOnce && elemCount > 0) {
                s_imguiCmdOnce = 1;
                const ImDrawVert& sv0 = vtxSrc[idxPtr[0] + pcmd->VtxOffset];
                const ImDrawVert& sv2 = vtxSrc[idxPtr[(elemCount > 2) ? 2 : 0] + pcmd->VtxOffset];
                ps3BootTraceFmt("rsx: imgui cmd clip=(%d,%d,%d,%d) tex=%u cnt=%u p0=(%d,%d) p2=(%d,%d) uv0=(%d,%d) col=0x%08x",
                                (int)cMinX, (int)cMinY, (int)cMaxX, (int)cMaxY,
                                (unsigned)texId, (unsigned)elemCount,
                                (int)sv0.pos.x, (int)sv0.pos.y, (int)sv2.pos.x, (int)sv2.pos.y,
                                (int)(sv0.uv.x * 1000.0f), (int)(sv0.uv.y * 1000.0f),
                                (unsigned)sv0.col);
            }
            if (texId > 0 && texId < RSX_MAX_TEXTURES && g_textures[texId].allocated && g_textures[texId].vramPtr != NULL) {
                RsxTexture& rt = g_textures[texId];
                rt.lastUsedFrame = g_frameCount + 1;
                rsxBindUiTexture(rt.offset, rt.width, rt.height, rt.pitch, 1, rt.isFbTex, rt.isSwizzled);
            } else {
                rsxBindUiTexture(0, 0, 0, 0, 0, 0);
            }

            rsxDrawVertexArray(g_gcmCtx, GCM_TYPE_TRIANGLES, 0, elemCount);
        }
    }

    rsxSetScissor(g_gcmCtx, 0, 0, g_displayWidth, g_displayHeight);
}

static void encodeRgbWeight(int c, int item, bool inputsHaveAlpha, float out[4][4]) {
    memset(out, 0, 16 * sizeof(float));
    if (c == 1) {
        if (item == SHADER_TEXEL0) item = SHADER_TEXEL1;
        else if (item == SHADER_TEXEL1) item = SHADER_TEXEL0;
        else if (item == SHADER_TEXEL0A) item = SHADER_TEXEL1A;
        else if (item == SHADER_TEXEL1A) item = SHADER_TEXEL0A;
    }
    switch (item) {
        case SHADER_0: break;
        case SHADER_1: out[3][0] = 1.0f; break;
        case SHADER_TEXEL0: out[0][0] = 1.0f; break;
        case SHADER_TEXEL0A: out[0][1] = 1.0f; break;
        case SHADER_TEXEL1: out[0][2] = 1.0f; break;
        case SHADER_TEXEL1A: out[0][3] = 1.0f; break;
        case SHADER_COMBINED: out[2][3] = 1.0f; break;
        case SHADER_NOISE: out[3][1] = 1.0f; break;
        case SHADER_INPUT_1: out[1][0] = 1.0f; break;
        case SHADER_INPUT_2: out[1][1] = 1.0f; break;
        case SHADER_INPUT_3: out[1][2] = 1.0f; break;
        case SHADER_INPUT_4: out[1][3] = 1.0f; break;
        case SHADER_INPUT_5: out[2][0] = 1.0f; break;
        case SHADER_INPUT_6: out[2][1] = 1.0f; break;
        case SHADER_INPUT_7: out[2][2] = 1.0f; break;
        default: break;
    }
    (void)inputsHaveAlpha;
}

static void encodeAlpWeight(int c, int item, float out[3][4]) {
    memset(out, 0, 12 * sizeof(float));
    if (c == 1) {
        if (item == SHADER_TEXEL0) item = SHADER_TEXEL1;
        else if (item == SHADER_TEXEL1) item = SHADER_TEXEL0;
        else if (item == SHADER_TEXEL0A) item = SHADER_TEXEL1A;
        else if (item == SHADER_TEXEL1A) item = SHADER_TEXEL0A;
    }
    switch (item) {
        case SHADER_0: break;
        case SHADER_1: out[2][3] = 1.0f; break;
        case SHADER_TEXEL0:
        case SHADER_TEXEL0A: out[0][0] = 1.0f; break;
        case SHADER_TEXEL1:
        case SHADER_TEXEL1A: out[0][1] = 1.0f; break;
        case SHADER_COMBINED: out[0][2] = 1.0f; break;
        case SHADER_NOISE: out[0][3] = 1.0f; break;
        case SHADER_INPUT_1: out[1][0] = 1.0f; break;
        case SHADER_INPUT_2: out[1][1] = 1.0f; break;
        case SHADER_INPUT_3: out[1][2] = 1.0f; break;
        case SHADER_INPUT_4: out[1][3] = 1.0f; break;
        case SHADER_INPUT_5: out[2][0] = 1.0f; break;
        case SHADER_INPUT_6: out[2][1] = 1.0f; break;
        case SHADER_INPUT_7: out[2][2] = 1.0f; break;
        default: break;
    }
}

namespace Fast {

const char* GfxRenderingAPIRSX::GetName() {
    return "PS3 RSX Fast3D";
}

int GfxRenderingAPIRSX::GetMaxTextureSize() {
    return 1024;
}

GfxClipParameters GfxRenderingAPIRSX::GetClipParameters() {
    return { false, false };
}

void GfxRenderingAPIRSX::UnloadShader(ShaderProgram* oldPrg) {
    (void)oldPrg;
}

void GfxRenderingAPIRSX::LoadShader(ShaderProgram* newPrg) {
    g_curShader = newPrg;
}

namespace {

enum {
    FP_OP_MOV  = 0x01,
    FP_OP_MUL  = 0x02,
    FP_OP_ADD  = 0x03,
    FP_OP_MAD  = 0x04,
    FP_OP_DP3  = 0x05,
    FP_OP_DP4  = 0x06,
    FP_OP_MIN  = 0x08,
    FP_OP_MAX  = 0x09,
    FP_OP_FRC  = 0x10,
    FP_OP_FLR  = 0x11,
    FP_OP_TEX  = 0x17,
    FP_OP_SIN  = 0x23,
    FP_OP_MOVC = 0x41,
    FP_OP_KIL  = 0x52
};

enum {
    FP_ATTR_WPOS = 0,
    FP_ATTR_COL0 = 1,
    FP_ATTR_COL1 = 2,
    FP_ATTR_TEX0 = 4,
    FP_ATTR_TEX1 = 5,
    FP_ATTR_TEX2 = 6,
    FP_ATTR_TEX3 = 7,
    FP_ATTR_TEX4 = 8,
    FP_ATTR_TEX5 = 9,
    FP_ATTR_TEX6 = 10,
    FP_ATTR_TEX7 = 11
};

enum {
    FP_REG_OUT   = 0,
    FP_REG_TEX0  = 1,
    FP_REG_TEX1  = 2,
    FP_REG_NOISE = 3,
    FP_REG_COMB  = 4,
    FP_REG_SCR0  = 5,
    FP_REG_SCR1  = 6,
    FP_REG_SCR2  = 7,
    FP_REG_SCR3  = 8,
    FP_REG_TMP0  = 9,
    FP_REG_TMP1  = 10
};

struct FpSrc {
    uint8_t type;
    uint8_t reg;
    uint8_t swz;
    bool neg;
    float cval[4];
};

static inline FpSrc fpUnused(void) {
    FpSrc s = { 0, 0, 0xE4u, false, { 0.0f, 0.0f, 0.0f, 0.0f } };
    return s;
}

static inline FpSrc fpTemp(uint8_t reg, uint8_t swz = 0xE4u, bool neg = false) {
    FpSrc s = { 0, reg, swz, neg, { 0.0f, 0.0f, 0.0f, 0.0f } };
    return s;
}

static inline FpSrc fpInput(uint8_t attr, uint8_t swz = 0xE4u, bool neg = false) {
    FpSrc s = { 1, attr, swz, neg, { 0.0f, 0.0f, 0.0f, 0.0f } };
    return s;
}

static inline FpSrc fpConst4(float f0, float f1, float f2, float f3, uint8_t swz = 0xE4u, bool neg = false) {
    FpSrc s = { 2, 0, swz, neg, { f0, f1, f2, f3 } };
    return s;
}

static inline FpSrc fpConst1(float v, bool neg = false) {
    return fpConst4(v, v, v, v, 0x00u, neg);
}

static inline bool fpSrcSame(const FpSrc& a, const FpSrc& b) {
    if (a.type != b.type || a.reg != b.reg || a.swz != b.swz || a.neg != b.neg) {
        return false;
    }
    if (a.type == 2) {
        return a.cval[0] == b.cval[0] && a.cval[1] == b.cval[1] &&
               a.cval[2] == b.cval[2] && a.cval[3] == b.cval[3];
    }
    return true;
}

static inline bool fpIsZero(const FpSrc& s) {
    return s.type == 2 && !s.neg && s.cval[0] == 0.0f && s.cval[1] == 0.0f &&
           s.cval[2] == 0.0f && s.cval[3] == 0.0f;
}

static inline bool fpIsOne(const FpSrc& s) {
    return s.type == 2 && !s.neg && s.cval[0] == 1.0f && s.cval[1] == 1.0f &&
           s.cval[2] == 1.0f && s.cval[3] == 1.0f;
}

struct FpBuilder {
    uint32_t words[256 * 4];
    uint32_t qwords;
    int32_t lastInsnQword;
    uint8_t lastOpcode;
    uint16_t texcoordMask;
    uint8_t maxReg;
    bool usesKil;
    bool overflow;

    void reset(void) {
        qwords = 0;
        lastInsnQword = -1;
        lastOpcode = 0;
        texcoordMask = 0;
        maxReg = 1;
        usesKil = false;
        overflow = false;
    }

    static inline uint32_t swap16(uint32_t v) {
        return (v << 16) | (v >> 16);
    }

    static inline uint32_t packSrcWord(const FpSrc& s) {
        uint32_t regBits = (s.type == 0) ? (((uint32_t)(s.reg & 0x3Fu)) << 2) : 0u;
        return ((uint32_t)(s.type & 3u)) |
               regBits |
               (((uint32_t)(s.swz & 0xFFu)) << 9) |
               (s.neg ? 0x00020000u : 0u);
    }

    int32_t emitOp(uint8_t op, bool sat, uint8_t dstReg, bool halfDst, uint8_t mask,
                   uint8_t cond, uint8_t condSwz, uint8_t texUnit,
                   FpSrc s0, FpSrc s1, FpSrc s2, int16_t* outConstQword = nullptr) {
        if (overflow || qwords + 4u >= 256u) {
            overflow = true;
            return -1;
        }
        int attr = -1;
        FpSrc* srcs[3] = { &s0, &s1, &s2 };
        uint8_t scratchIdx = 0;
        for (int i = 0; i < 3; ++i) {
            if (srcs[i]->type == 1) {
                if (attr < 0) {
                    attr = srcs[i]->reg;
                } else if (attr != (int)srcs[i]->reg) {
                    uint8_t tmp = (scratchIdx == 0) ? FP_REG_TMP0 : FP_REG_TMP1;
                    scratchIdx++;
                    emitOp(FP_OP_MOV, false, tmp, false, 0x0Fu, 7, 0xE4u, 0,
                           fpInput(srcs[i]->reg, 0xE4u, false), fpUnused(), fpUnused(), nullptr);
                    srcs[i]->type = 0;
                    srcs[i]->reg = tmp;
                }
            }
        }
        bool hasConst = false;
        float constVal[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for (int i = 0; i < 3; ++i) {
            if (srcs[i]->type == 2) {
                if (!hasConst) {
                    hasConst = true;
                    memcpy(constVal, srcs[i]->cval, 16);
                } else if (memcmp(constVal, srcs[i]->cval, 16) != 0) {
                    uint8_t tmp = (scratchIdx == 0) ? FP_REG_TMP0 : FP_REG_TMP1;
                    scratchIdx++;
                    FpSrc mvConst = *srcs[i];
                    mvConst.neg = false;
                    mvConst.swz = 0xE4u;
                    emitOp(FP_OP_MOV, false, tmp, false, 0x0Fu, 7, 0xE4u, 0,
                           mvConst, fpUnused(), fpUnused(), nullptr);
                    srcs[i]->type = 0;
                    srcs[i]->reg = tmp;
                }
            }
        }
        if (overflow || qwords + (hasConst ? 2u : 1u) >= 256u) {
            overflow = true;
            return -1;
        }
        bool hasTexAttr = false;
        if (attr >= 4 && attr <= 11) {
            texcoordMask |= (uint16_t)(1u << (attr - 4));
            hasTexAttr = true;
        }
        if (op == FP_OP_KIL) {
            usesKil = true;
        }
        if (dstReg < 63u && dstReg > maxReg) {
            maxReg = dstReg;
        }
        for (int i = 0; i < 3; ++i) {
            if (srcs[i]->type == 0 && srcs[i]->reg < 63u && srcs[i]->reg > maxReg) {
                maxReg = srcs[i]->reg;
            }
        }

        uint32_t w0 = (((uint32_t)(op & 0x7Fu)) << 24) |
                      (sat ? 0x80000000u : 0u) |
                      (((uint32_t)(texUnit & 0x0Fu)) << 17) |
                      (((uint32_t)((attr >= 0 ? attr : 0) & 0x0Fu)) << 13) |
                      (((uint32_t)(mask & 0x0Fu)) << 9) |
                      (halfDst ? 0x00000100u : 0u) |
                      (((uint32_t)(dstReg & 0x3Fu)) << 1);
        uint32_t w1 = (((uint32_t)(condSwz & 0xFFu)) << 21) |
                      (((uint32_t)(cond & 7u)) << 18) |
                      packSrcWord(s0);
        uint32_t w2 = packSrcWord(s1);
        uint32_t w3 = (hasTexAttr ? 0x3FE00000u : 0u) | packSrcWord(s2);

        uint32_t qi = qwords;
        lastInsnQword = (int32_t)qi;
        lastOpcode = op;
        words[qi * 4u + 0u] = swap16(w0);
        words[qi * 4u + 1u] = swap16(w1);
        words[qi * 4u + 2u] = swap16(w2);
        words[qi * 4u + 3u] = swap16(w3);
        qwords++;

        if (hasConst) {
            if (outConstQword) {
                *outConstQword = (int16_t)qwords;
            }
            uint32_t cw[4];
            memcpy(cw, constVal, 16);
            for (int k = 0; k < 4; ++k) {
                words[qwords * 4u + (uint32_t)k] = swap16(cw[k]);
            }
            qwords++;
        } else if (outConstQword) {
            *outConstQword = -1;
        }
        return (int32_t)qi;
    }
};

static inline int fpMapCycleItem(int cycle, int item) {
    if (cycle == 1) {
        if (item == SHADER_TEXEL0) return SHADER_TEXEL1;
        if (item == SHADER_TEXEL1) return SHADER_TEXEL0;
        if (item == SHADER_TEXEL0A) return SHADER_TEXEL1A;
        if (item == SHADER_TEXEL1A) return SHADER_TEXEL0A;
    }
    return item;
}

static inline FpSrc fpResolveItem(int cycle, int rawItem, bool isAlpha) {
    int item = fpMapCycleItem(cycle, rawItem);
    uint8_t swz = isAlpha ? 0xFFu : 0xE4u;
    switch (item) {
        case SHADER_0: return fpConst1(0.0f);
        case SHADER_1: return fpConst1(1.0f);
        case SHADER_TEXEL0: return fpTemp(FP_REG_TEX0, swz);
        case SHADER_TEXEL0A: return fpTemp(FP_REG_TEX0, 0xFFu);
        case SHADER_TEXEL1: return fpTemp(FP_REG_TEX1, swz);
        case SHADER_TEXEL1A: return fpTemp(FP_REG_TEX1, 0xFFu);
        case SHADER_COMBINED: return (cycle == 1) ? fpTemp(FP_REG_COMB, swz) : fpConst1(1.0f);
        case SHADER_NOISE: return fpTemp(FP_REG_NOISE, 0x00u);
        case SHADER_INPUT_1: return fpInput(FP_ATTR_COL0, swz);
        case SHADER_INPUT_2: return fpInput(FP_ATTR_COL1, swz);
        case SHADER_INPUT_3: return fpInput(FP_ATTR_TEX4, swz);
        case SHADER_INPUT_4: return fpInput(FP_ATTR_TEX5, swz);
        case SHADER_INPUT_5: return fpInput(FP_ATTR_TEX6, swz);
        case SHADER_INPUT_6: return fpInput(FP_ATTR_TEX7, swz);
        case SHADER_INPUT_7: return fpInput(FP_ATTR_TEX3, swz);
        default: return fpConst1(0.0f);
    }
}

static void fpEmitCombinerChannel(FpBuilder& b, uint8_t dstReg, uint8_t mask, int cycle,
                                  const int items[4], bool isAlpha) {
    FpSrc a = fpResolveItem(cycle, items[0], isAlpha);
    FpSrc bOp = fpResolveItem(cycle, items[1], isAlpha);
    FpSrc c = fpResolveItem(cycle, items[2], isAlpha);
    FpSrc d = fpResolveItem(cycle, items[3], isAlpha);

    bool sameAB = fpSrcSame(a, bOp);
    bool zeroA = fpIsZero(a);
    bool zeroB = fpIsZero(bOp);
    bool zeroC = fpIsZero(c);
    bool zeroD = fpIsZero(d);
    bool oneC = fpIsOne(c);
    bool doSingle = zeroC || sameAB;
    bool doMultiply = zeroB && zeroD;
    bool doMix = fpSrcSame(bOp, d);
    bool needWrap = !(doSingle || doMultiply || doMix);
    bool sat = !needWrap;

    if (doSingle) {
        b.emitOp(FP_OP_MOV, sat, dstReg, false, mask, 7, 0xE4u, 0,
                 d, fpUnused(), fpUnused());
    } else if (oneC) {
        if (zeroB && zeroD) {
            b.emitOp(FP_OP_MOV, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     a, fpUnused(), fpUnused());
        } else if (zeroB) {
            b.emitOp(FP_OP_ADD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     a, d, fpUnused());
        } else if (zeroD) {
            FpSrc negB = bOp;
            negB.neg = !negB.neg;
            b.emitOp(FP_OP_ADD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     a, negB, fpUnused());
        } else {
            FpSrc negB = bOp;
            negB.neg = !negB.neg;
            b.emitOp(FP_OP_ADD, false, FP_REG_SCR0, false, mask, 7, 0xE4u, 0,
                     a, negB, fpUnused());
            b.emitOp(FP_OP_ADD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     fpTemp(FP_REG_SCR0), d, fpUnused());
        }
    } else if (zeroB && zeroD) {
        b.emitOp(FP_OP_MUL, sat, dstReg, false, mask, 7, 0xE4u, 0,
                 a, c, fpUnused());
    } else if (zeroA && zeroD) {
        FpSrc negB = bOp;
        negB.neg = !negB.neg;
        b.emitOp(FP_OP_MUL, sat, dstReg, false, mask, 7, 0xE4u, 0,
                 negB, c, fpUnused());
    } else if (zeroB) {
        b.emitOp(FP_OP_MAD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                 a, c, d);
    } else if (zeroA) {
        FpSrc negB = bOp;
        negB.neg = !negB.neg;
        b.emitOp(FP_OP_MAD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                 negB, c, d);
    } else {
        FpSrc negB = bOp;
        negB.neg = !negB.neg;
        b.emitOp(FP_OP_ADD, false, FP_REG_SCR0, false, mask, 7, 0xE4u, 0,
                 a, negB, fpUnused());
        if (zeroD) {
            b.emitOp(FP_OP_MUL, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     fpTemp(FP_REG_SCR0), c, fpUnused());
        } else {
            b.emitOp(FP_OP_MAD, sat, dstReg, false, mask, 7, 0xE4u, 0,
                     fpTemp(FP_REG_SCR0), c, d);
        }
    }

    if (needWrap) {
        b.emitOp(FP_OP_ADD, false, FP_REG_SCR3, false, mask, 7, 0xE4u, 0,
                 fpTemp(dstReg), fpConst1(0.50196f), fpUnused());
        b.emitOp(FP_OP_MUL, false, FP_REG_SCR3, false, mask, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR3), fpConst1(0.49902f), fpUnused());
        b.emitOp(FP_OP_FRC, false, FP_REG_SCR3, false, mask, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR3), fpUnused(), fpUnused());
        FpSrc wc = fpConst4(0.50196f, 2.00392f, 0.0f, 0.0f, 0xE4u, false);
        FpSrc mulW = wc;
        mulW.swz = 0x55u;
        FpSrc subY = wc;
        subY.swz = 0x00u;
        subY.neg = true;
        b.emitOp(FP_OP_MAD, true, dstReg, false, mask, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR3), mulW, subY);
    }
}

}

static void rsxCompileSpecializedFp(Fast::ShaderProgram* prg) {
    prg->specValid = false;
    prg->specDynamic = false;
    prg->specUcode = NULL;
    prg->specSize = 0;
    prg->specQwords = 0;
    prg->specUsesClamp[0] = false;
    prg->specUsesClamp[1] = false;
    prg->specUsesNoise = false;
    prg->specUsesGray = false;
    prg->specClampQword[0] = -1;
    prg->specClampQword[1] = -1;
    prg->specNoiseQword = -1;
    prg->specGrayQword = -1;
    prg->staticFpPtr = NULL;
    prg->staticFpOffset = 0;

    const struct CCFeatures& cc = prg->cc;
    int numCycles = cc.opt_2cyc ? 2 : 1;

    bool usesTex[2] = { false, false };
    bool usesNoiseItem = false;
    for (int c = 0; c < numCycles; ++c) {
        for (int ch = 0; ch < 2; ++ch) {
            if (ch == 1 && !cc.opt_alpha) {
                continue;
            }
            for (int s = 0; s < 4; ++s) {
                int item = fpMapCycleItem(c, cc.c[c][ch][s]);
                if (item == SHADER_TEXEL0 || item == SHADER_TEXEL0A) usesTex[0] = true;
                if (item == SHADER_TEXEL1 || item == SHADER_TEXEL1A) usesTex[1] = true;
                if (item == SHADER_NOISE) usesNoiseItem = true;
            }
        }
    }
    bool needNoise = (cc.opt_alpha && cc.opt_noise) || usesNoiseItem;

    FpBuilder b;
    b.reset();

    for (int t = 0; t < 2; ++t) {
        if (!usesTex[t]) {
            continue;
        }
        uint8_t dstReg = (t == 0) ? FP_REG_TEX0 : FP_REG_TEX1;
        uint8_t attr = (uint8_t)(FP_ATTR_TEX0 + t);
        bool clampS = cc.clamp[t][0];
        bool clampT = cc.clamp[t][1];
        if (!clampS && !clampT) {
            b.emitOp(FP_OP_TEX, false, dstReg, false, 0x0Fu, 7, 0xE4u, (uint8_t)t,
                     fpInput(attr), fpUnused(), fpUnused());
        } else {
            prg->specUsesClamp[t] = true;
            if (!(clampS && clampT)) {
                b.emitOp(FP_OP_MOV, false, FP_REG_TMP0, false, 0x03u, 7, 0xE4u, 0,
                         fpInput(attr), fpUnused(), fpUnused());
            }
            uint8_t cmask = (uint8_t)((clampS ? 1u : 0u) | (clampT ? 2u : 0u));
            FpSrc cClamp = fpConst4(0.0f, 0.0f, 0.0f, 0.0f, 0xE4u, false);
            b.emitOp(FP_OP_MAX, false, FP_REG_TMP0, false, cmask, 7, 0xE4u, 0,
                     fpInput(attr), cClamp, fpUnused(), &prg->specClampQword[t]);
            b.emitOp(FP_OP_MIN, false, FP_REG_TMP0, false, cmask, 7, 0xE4u, 0,
                     fpTemp(FP_REG_TMP0), fpInput(attr, (uint8_t)(2u | (3u << 2) | (0u << 4) | (1u << 6))), fpUnused());
            b.emitOp(FP_OP_TEX, false, dstReg, false, 0x0Fu, 7, 0xE4u, (uint8_t)t,
                     fpTemp(FP_REG_TMP0), fpUnused(), fpUnused());
        }
    }

    if (needNoise) {
        prg->specUsesNoise = true;
        FpSrc np0 = fpConst4(1.0f, 0.0f, 0.0f, 0.0f, 0xE4u, false);
        b.emitOp(FP_OP_MOV, false, FP_REG_TMP1, false, 0x03u, 7, 0xE4u, 0,
                 np0, fpUnused(), fpUnused(), &prg->specNoiseQword);
        b.emitOp(FP_OP_MUL, false, FP_REG_TMP0, false, 0x03u, 7, 0xE4u, 0,
                 fpInput(FP_ATTR_WPOS), fpTemp(FP_REG_TMP1, 0x00u), fpUnused());
        b.emitOp(FP_OP_FLR, false, FP_REG_TMP0, false, 0x03u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0), fpUnused(), fpUnused());
        b.emitOp(FP_OP_MOV, false, FP_REG_TMP0, false, 0x04u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP1, 0x55u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_SIN, false, FP_REG_TMP1, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_SIN, false, FP_REG_TMP1, false, 0x02u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x55u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_SIN, false, FP_REG_TMP1, false, 0x04u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0xAAu), fpUnused(), fpUnused());
        FpSrc np1 = fpConst4(12.9898f, 78.233f, 37.719f, 43758.547f, 0xE4u, false);
        b.emitOp(FP_OP_DP3, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP1), np1, fpUnused());
        b.emitOp(FP_OP_SIN, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
        FpSrc np1w = np1;
        np1w.swz = 0xFFu;
        b.emitOp(FP_OP_MUL, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), np1w, fpUnused());
        b.emitOp(FP_OP_FRC, false, FP_REG_NOISE, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
    }

    for (int c = 0; c < numCycles; ++c) {
        uint8_t cycDst = (cc.opt_2cyc && c == 0) ? FP_REG_COMB : FP_REG_OUT;
        if (cc.opt_alpha && cc.color_alpha_same[c]) {
            fpEmitCombinerChannel(b, cycDst, 0x0Fu, c, cc.c[c][0], false);
        } else {
            fpEmitCombinerChannel(b, cycDst, 0x07u, c, cc.c[c][0], false);
            if (cc.opt_alpha) {
                fpEmitCombinerChannel(b, cycDst, 0x08u, c, cc.c[c][1], true);
            } else if (cycDst == FP_REG_OUT) {
                b.emitOp(FP_OP_MOV, false, FP_REG_OUT, false, 0x08u, 7, 0xE4u, 0,
                         fpConst1(1.0f), fpUnused(), fpUnused());
            }
        }
    }

    if (cc.opt_fog) {
        b.emitOp(FP_OP_ADD, false, FP_REG_SCR0, false, 0x07u, 7, 0xE4u, 0,
                 fpInput(FP_ATTR_TEX2), fpTemp(FP_REG_OUT, 0xE4u, true), fpUnused());
        b.emitOp(FP_OP_MAD, false, FP_REG_OUT, false, 0x07u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR0), fpInput(FP_ATTR_TEX2, 0xFFu), fpTemp(FP_REG_OUT));
    }

    if (cc.opt_alpha && cc.opt_texture_edge) {
        b.emitOp(FP_OP_ADD, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_OUT, 0xFFu), fpConst1(0.12f, true), fpUnused());
        b.emitOp(FP_OP_MOVC, false, 63, true, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_KIL, false, 63, false, 0x0Fu, 1, 0x00u, 0,
                 fpUnused(), fpUnused(), fpUnused());
        b.emitOp(FP_OP_MOV, false, FP_REG_OUT, false, 0x08u, 7, 0xE4u, 0,
                 fpConst1(1.0f), fpUnused(), fpUnused());
    }

    if (cc.opt_alpha && cc.opt_noise) {
        b.emitOp(FP_OP_ADD, true, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_NOISE, 0x00u), fpTemp(FP_REG_OUT, 0xFFu), fpUnused());
        b.emitOp(FP_OP_FLR, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_MUL, false, FP_REG_OUT, false, 0x08u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_OUT, 0xFFu), fpTemp(FP_REG_TMP0, 0x00u), fpUnused());
    }

    if (cc.opt_grayscale) {
        prg->specUsesGray = true;
        b.emitOp(FP_OP_DP3, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_OUT), fpConst4(0.33333334f, 0.33333334f, 0.33333334f, 0.0f), fpUnused());
        FpSrc cGray = fpConst4(0.0f, 0.0f, 0.0f, 0.0f, 0xE4u, false);
        b.emitOp(FP_OP_MOV, false, FP_REG_TMP1, false, 0x0Fu, 7, 0xE4u, 0,
                 cGray, fpUnused(), fpUnused(), &prg->specGrayQword);
        b.emitOp(FP_OP_MUL, false, FP_REG_SCR0, false, 0x07u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP1), fpTemp(FP_REG_TMP0, 0x00u), fpUnused());
        b.emitOp(FP_OP_ADD, false, FP_REG_SCR1, false, 0x07u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR0), fpTemp(FP_REG_OUT, 0xE4u, true), fpUnused());
        b.emitOp(FP_OP_MAD, false, FP_REG_OUT, false, 0x07u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_SCR1), fpTemp(FP_REG_TMP1, 0xFFu), fpTemp(FP_REG_OUT));
    }

    if (cc.opt_alpha_threshold) {
        b.emitOp(FP_OP_ADD, false, FP_REG_TMP0, false, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_OUT, 0xFFu), fpConst1(0.03137f, true), fpUnused());
        b.emitOp(FP_OP_MOVC, false, 63, true, 0x01u, 7, 0xE4u, 0,
                 fpTemp(FP_REG_TMP0, 0x00u), fpUnused(), fpUnused());
        b.emitOp(FP_OP_KIL, false, 63, false, 0x0Fu, 1, 0x00u, 0,
                 fpUnused(), fpUnused(), fpUnused());
    }

    if (cc.opt_invisible) {
        b.emitOp(FP_OP_MOV, false, FP_REG_OUT, false, 0x08u, 7, 0xE4u, 0,
                 fpConst1(0.0f), fpUnused(), fpUnused());
    }

    if (b.lastInsnQword < 0 || b.lastOpcode == FP_OP_KIL) {
        b.emitOp(FP_OP_MOV, false, FP_REG_OUT, false, 0x0Fu, 7, 0xE4u, 0,
                 fpTemp(FP_REG_OUT), fpUnused(), fpUnused());
    }
    if (b.overflow || b.lastInsnQword < 0) {
        return;
    }

    b.words[(uint32_t)b.lastInsnQword * 4u] |= FpBuilder::swap16(1u);
    prg->specQwords = b.qwords;
    prg->specSize = b.qwords * 16u;
    prg->specUcode = new uint8_t[prg->specSize];
    memcpy(prg->specUcode, b.words, prg->specSize);

    memset(&prg->specFp, 0, sizeof(prg->specFp));
    prg->specFp.magic = 0x4650u;
    prg->specFp.num_regs = (u16)(b.maxReg + 1u);
    if (prg->specFp.num_regs < 2u) {
        prg->specFp.num_regs = 2u;
    }
    prg->specFp.num_insn = (u16)b.qwords;
    prg->specFp.attr_off = 36u;
    prg->specFp.const_off = 36u;
    prg->specFp.ucode_off = 36u;
    prg->specFp.fp_control = b.usesKil ? 0x000000C0u : 0x00000040u;
    prg->specFp.texcoords = b.texcoordMask;
    prg->specFp.texcoord2D = 0u;
    prg->specFp.texcoord3D = 0u;

    prg->specDynamic = (prg->specClampQword[0] >= 0 || prg->specClampQword[1] >= 0 ||
                        prg->specNoiseQword >= 0 || prg->specGrayQword >= 0);
    prg->specValid = true;

    if (!prg->specDynamic && g_rsxReady) {
        uint32_t allocSz = (prg->specSize + 127u) & ~127u;
        if (allocSz < 128u) allocSz = 128u;
        prg->staticFpPtr = (uint8_t*)rsxMemalign(128, allocSz);
        if (prg->staticFpPtr) {
            if (rsxAddressToOffset(prg->staticFpPtr, &prg->staticFpOffset) == 0) {
                rsxWriteWords(prg->staticFpPtr, prg->specUcode, prg->specSize);
            } else {
                rsxFree(prg->staticFpPtr);
                prg->staticFpPtr = NULL;
                prg->staticFpOffset = 0;
            }
        }
    }

    static int s_specLogs = 0;
    if (g_frameCount <= 120u && s_specLogs < 16) {
        s_specLogs++;
        ps3BootTraceFmt("shader: #%d id0=0x%llx id1=0x%llx qw=%u regs=%u ctrl=0x%x tc=0x%x dyn=%d st=0x%x f=%u",
                        s_specLogs, (unsigned long long)prg->shader_id0,
                        (unsigned long long)prg->shader_id1,
                        (unsigned)prg->specQwords, (unsigned)prg->specFp.num_regs,
                        (unsigned)prg->specFp.fp_control, (unsigned)prg->specFp.texcoords,
                        prg->specDynamic ? 1 : 0, (unsigned)prg->staticFpOffset,
                        (unsigned)g_frameCount);
    }
}

void GfxRenderingAPIRSX::ClearShaderCache() {
    if (g_frameCount <= 120u) {
        ps3BootTraceFmt("rsx: clearShaderCache f=%u n=%u", (unsigned)g_frameCount, (unsigned)g_shaderPool.size());
    }
    for (auto* prg : g_shaderPool) {
        if (prg->staticFpPtr) {
            rsxDeferredFree(prg->staticFpPtr, g_frameCount + 1u);
            prg->staticFpPtr = NULL;
        }
        delete[] prg->specUcode;
        prg->specUcode = NULL;
        delete prg;
    }
    g_shaderPool.clear();
    g_shaderMap.clear();
    g_shaderMru[0] = NULL;
    g_shaderMru[1] = NULL;
    g_curShader = NULL;
    g_fpCache.valid = 0;
}

ShaderProgram* GfxRenderingAPIRSX::CreateAndLoadNewShader(uint64_t shaderId0, uint64_t shaderId1) {
    ShaderProgram* prg = new ShaderProgram();
    memset(prg, 0, sizeof(*prg));
    prg->shader_id0 = shaderId0;
    prg->shader_id1 = shaderId1;

    gfx_cc_get_features(shaderId0, shaderId1, &prg->cc);

    prg->num_inputs = (uint8_t)prg->cc.numInputs;
    prg->used_textures[0] = prg->cc.usedTextures[0];
    prg->used_textures[1] = prg->cc.usedTextures[1];

    int numCycles = prg->cc.opt_2cyc ? 2 : 1;
    for (int c = 0; c < 2; ++c) {
        for (int slot = 0; slot < 4; ++slot) {
            int rgbItem = (c < numCycles) ? prg->cc.c[c][0][slot] : SHADER_0;
            int alpItem = (c < numCycles && prg->cc.opt_alpha) ? prg->cc.c[c][1][slot] : SHADER_0;
            if (!prg->cc.opt_alpha && slot == 3) {
                alpItem = SHADER_1;
            }
            encodeRgbWeight(c, rgbItem, prg->cc.opt_alpha, &prg->cyc_consts[c][slot * 7]);
            encodeAlpWeight(c, alpItem, &prg->cyc_consts[c][slot * 7 + 4]);
        }
    }

    prg->misc0[0] = prg->cc.opt_alpha ? 1.0f : 0.0f;
    prg->misc0[1] = prg->cc.opt_fog ? 1.0f : 0.0f;
    prg->misc0[2] = (prg->cc.opt_alpha && prg->cc.opt_texture_edge) ? 1.0f : 0.0f;
    prg->misc0[3] = (prg->cc.opt_alpha && prg->cc.opt_noise) ? 1.0f : 0.0f;

    prg->misc1[0] = prg->cc.opt_alpha_threshold ? 1.0f : 0.0f;
    prg->misc1[1] = prg->cc.opt_invisible ? 1.0f : 0.0f;
    prg->misc1[2] = prg->cc.opt_grayscale ? 1.0f : 0.0f;
    prg->misc1[3] = 0.33333334f;

    prg->cyc2_flag[0] = prg->cc.opt_2cyc ? 1.0f : 0.0f;
    prg->cyc2_flag[1] = 0.0f;
    prg->cyc2_flag[2] = 0.0f;
    prg->cyc2_flag[3] = 0.0f;

    rsxCompileSpecializedFp(prg);

    g_shaderPool.push_back(prg);
    g_shaderMap[{ shaderId0, shaderId1 }] = prg;
    g_shaderMru[1] = g_shaderMru[0];
    g_shaderMru[0] = prg;
    g_curShader = prg;
    return prg;
}

ShaderProgram* GfxRenderingAPIRSX::LookupShader(uint64_t shaderId0, uint64_t shaderId1) {
    if (g_shaderMru[0] && g_shaderMru[0]->shader_id0 == shaderId0 && g_shaderMru[0]->shader_id1 == shaderId1) {
        return g_shaderMru[0];
    }
    if (g_shaderMru[1] && g_shaderMru[1]->shader_id0 == shaderId0 && g_shaderMru[1]->shader_id1 == shaderId1) {
        Fast::ShaderProgram* hit = g_shaderMru[1];
        g_shaderMru[1] = g_shaderMru[0];
        g_shaderMru[0] = hit;
        return hit;
    }
    auto it = g_shaderMap.find({ shaderId0, shaderId1 });
    if (it != g_shaderMap.end()) {
        g_shaderMru[1] = g_shaderMru[0];
        g_shaderMru[0] = it->second;
        return it->second;
    }
    return nullptr;
}

void GfxRenderingAPIRSX::ShaderGetInfo(ShaderProgram* prg, uint8_t* numInputs, bool usedTextures[2]) {
    if (!prg) {
        *numInputs = 0;
        usedTextures[0] = false;
        usedTextures[1] = false;
        return;
    }
    *numInputs = prg->num_inputs;
    usedTextures[0] = prg->used_textures[0];
    usedTextures[1] = prg->used_textures[1];
}

uint32_t GfxRenderingAPIRSX::NewTexture() {
    for (uint32_t i = 1; i < g_numTextures; ++i) {
        if (!g_textures[i].allocated) {
            memset(&g_textures[i], 0, sizeof(RsxTexture));
            g_textures[i].allocated = 1;
            return i;
        }
    }
    if (g_numTextures >= RSX_MAX_TEXTURES) {
        uint32_t oldestId = 1;
        uint32_t oldestAge = 0;
        for (uint32_t i = 1; i < RSX_MAX_TEXTURES; ++i) {
            if (g_textures[i].isFbTex) {
                continue;
            }
            uint32_t age = g_frameCount - g_textures[i].lastUsedFrame;
            if (oldestAge == 0 || age > oldestAge) {
                oldestAge = age;
                oldestId = i;
            }
        }
        if (g_textures[oldestId].vramPtr != NULL) {
            rsxDeferredFree(g_textures[oldestId].vramPtr, g_textures[oldestId].lastUsedFrame);
            g_textures[oldestId].vramPtr = NULL;
        }
        memset(&g_textures[oldestId], 0, sizeof(RsxTexture));
        g_textures[oldestId].allocated = 1;
        return oldestId;
    }
    uint32_t id = g_numTextures++;
    memset(&g_textures[id], 0, sizeof(RsxTexture));
    g_textures[id].allocated = 1;
    return id;
}

void GfxRenderingAPIRSX::SelectTexture(int tile, uint32_t textureId) {
    if (tile < 0 || tile > 1) {
        return;
    }
    g_activeTile = tile;
    g_boundTex[tile] = textureId;
}

static inline bool rsxIsPow2(uint32_t v) {
    return v != 0u && (v & (v - 1u)) == 0u;
}

static inline uint32_t rsxLog2Pow2(uint32_t v) {
    uint32_t l = 0;
    while (v > 1u) {
        v >>= 1u;
        ++l;
    }
    return l;
}

static uint32_t rsxMortonIndex2D(uint32_t x, uint32_t y, uint32_t logW, uint32_t logH) {
    uint32_t minBits = (logW < logH) ? logW : logH;
    uint32_t idx = 0;
    for (uint32_t b = 0; b < minBits; ++b) {
        idx |= ((x >> b) & 1u) << (2u * b);
        idx |= ((y >> b) & 1u) << (2u * b + 1u);
    }
    if (logW > minBits) {
        idx |= (x >> minBits) << (2u * minBits);
    } else if (logH > minBits) {
        idx |= (y >> minBits) << (2u * minBits);
    }
    return idx;
}

static RsxTexture* rsxPrepareTextureVram(uint32_t texId, uint32_t width, uint32_t height,
                                         bool swizzle, uint32_t pitch, uint32_t totalBytes) {
    if (texId == 0 || texId >= RSX_MAX_TEXTURES || width == 0 || height == 0) {
        return NULL;
    }
    RsxTexture* tex = &g_textures[texId];
    uint32_t allocBytes = (totalBytes + 127u) & ~127u;
    if (allocBytes < 128u) {
        allocBytes = 128u;
    }
    uint32_t completedFrame = g_frameLabel ? *g_frameLabel : 0;
    bool inUseByGpu = (tex->vramPtr != NULL && tex->lastUsedFrame != 0 &&
                       (int32_t)(completedFrame - tex->lastUsedFrame) < 0);

    if (tex->vramPtr == NULL || tex->capacity < allocBytes || inUseByGpu) {
        if (tex->vramPtr != NULL) {
            rsxDeferredFree(tex->vramPtr, tex->lastUsedFrame);
            tex->vramPtr = NULL;
            tex->capacity = 0;
        }
        rsxCollectDeferredFrees(0);
        tex->vramPtr = (uint32_t*)rsxMemalign(128, allocBytes);
        if (!tex->vramPtr) {
            rsxWaitIdle();
            rsxCollectDeferredFrees(1);
            tex->vramPtr = (uint32_t*)rsxMemalign(128, allocBytes);
            if (!tex->vramPtr) {
                return NULL;
            }
        }
        rsxAddressToOffset(tex->vramPtr, &tex->offset);
        tex->capacity = allocBytes;
    }

    tex->width = (uint16_t)width;
    tex->height = (uint16_t)height;
    tex->pitch = pitch;
    tex->isFbTex = 0;
    tex->isSwizzled = swizzle ? 1 : 0;
    return tex;
}

void GfxRenderingAPIRSX::UploadTexture(const uint8_t* rgba32Buf, uint32_t width, uint32_t height) {
    uint32_t texId = g_boundTex[g_activeTile];
    if (!rgba32Buf) {
        return;
    }
    bool swizzle = (width >= 2u && height >= 2u && rsxIsPow2(width) && rsxIsPow2(height));
    uint32_t pitch = swizzle ? 0u : ((width * 4u + 63u) & ~63u);
    uint32_t totalBytes = swizzle ? (width * height * 4u) : (pitch * height);
    RsxTexture* tex = rsxPrepareTextureVram(texId, width, height, swizzle, pitch, totalBytes);
    if (!tex) {
        return;
    }
    g_perfWindowTexUp++;
    g_curFrameTexUp++;

    if (swizzle) {
        static uint32_t s_mortonEven[256];
        static int s_mortonLutReady = 0;
        if (!s_mortonLutReady) {
            for (uint32_t v = 0; v < 256u; ++v) {
                uint32_t m = 0u;
                for (uint32_t b = 0; b < 8u; ++b) {
                    m |= ((v >> b) & 1u) << (2u * b);
                }
                s_mortonEven[v] = m;
            }
            s_mortonLutReady = 1;
        }
        uint32_t numPx = width * height;
        uint32_t logW = rsxLog2Pow2(width);
        uint32_t logH = rsxLog2Pow2(height);
        uint32_t minBits = (logW < logH) ? logW : logH;
        uint32_t minMask = (1u << minBits) - 1u;
        const uint32_t* srcPx = (const uint32_t*)rgba32Buf;
        if (numPx <= 65536u) {
            static std::vector<uint32_t> s_swzScratch;
            if (s_swzScratch.size() < numPx) {
                s_swzScratch.resize(numPx);
            }
            uint32_t* dstBuf = s_swzScratch.data();
            if (width <= 256u && height <= 256u) {
                if (logW == minBits) {
                    for (uint32_t y = 0; y < height; ++y) {
                        uint32_t rowOff = y * width;
                        uint32_t yBits = (s_mortonEven[y & minMask] << 1u) | ((y >> minBits) << (2u * minBits));
                        for (uint32_t x = 0; x < width; ++x) {
                            dstBuf[yBits | s_mortonEven[x]] = srcPx[rowOff + x];
                        }
                    }
                } else {
                    for (uint32_t y = 0; y < height; ++y) {
                        uint32_t rowOff = y * width;
                        uint32_t yBits = (s_mortonEven[y] << 1u);
                        for (uint32_t x = 0; x < width; ++x) {
                            uint32_t xBits = s_mortonEven[x & minMask] | ((x >> minBits) << (2u * minBits));
                            dstBuf[yBits | xBits] = srcPx[rowOff + x];
                        }
                    }
                }
            } else {
                for (uint32_t y = 0; y < height; ++y) {
                    uint32_t rowOff = y * width;
                    for (uint32_t x = 0; x < width; ++x) {
                        dstBuf[rsxMortonIndex2D(x, y, logW, logH)] = srcPx[rowOff + x];
                    }
                }
            }
            rsxWriteWords(tex->vramPtr, dstBuf, totalBytes);
        } else {
            volatile uint32_t* dstPx = (volatile uint32_t*)tex->vramPtr;
            for (uint32_t y = 0; y < height; ++y) {
                uint32_t rowOff = y * width;
                for (uint32_t x = 0; x < width; ++x) {
                    dstPx[rsxMortonIndex2D(x, y, logW, logH)] = srcPx[rowOff + x];
                }
            }
            __asm__ __volatile__("eieio" ::: "memory");
        }
    } else {
        uint32_t rowBytes = width * 4u;
        for (uint32_t y = 0; y < height; ++y) {
            uint8_t* dstRow = (uint8_t*)tex->vramPtr + y * pitch;
            const uint8_t* srcRow = rgba32Buf + (y * rowBytes);
            rsxWriteWords(dstRow, srcRow, rowBytes);
        }
    }
    ps3RsxEnsureFifoSpace(4096);
    rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
    rsxInvalidateTexUnitCache();
}

void ps3RsxUploadAlpha8Texture(uint32_t texId, const uint8_t* alphaPixels, uint32_t width, uint32_t height) {
    if (!alphaPixels) {
        return;
    }
    bool swizzle = (width >= 2u && height >= 2u && rsxIsPow2(width) && rsxIsPow2(height));
    uint32_t pitch = swizzle ? 0u : ((width * 4u + 63u) & ~63u);
    uint32_t totalBytes = swizzle ? (width * height * 4u) : (pitch * height);
    RsxTexture* tex = rsxPrepareTextureVram(texId, width, height, swizzle, pitch, totalBytes);
    if (!tex) {
        return;
    }
    volatile uint32_t* dstPx = (volatile uint32_t*)tex->vramPtr;
    if (swizzle) {
        uint32_t logW = rsxLog2Pow2(width);
        uint32_t logH = rsxLog2Pow2(height);
        for (uint32_t y = 0; y < height; ++y) {
            uint32_t rowOff = y * width;
            for (uint32_t x = 0; x < width; ++x) {
                dstPx[rsxMortonIndex2D(x, y, logW, logH)] = 0xFFFFFF00u | (uint32_t)alphaPixels[rowOff + x];
            }
        }
    } else {
        uint32_t pitchWords = pitch >> 2;
        for (uint32_t y = 0; y < height; ++y) {
            volatile uint32_t* dstRow = dstPx + y * pitchWords;
            const uint8_t* srcRow = alphaPixels + y * width;
            for (uint32_t x = 0; x < width; ++x) {
                dstRow[x] = 0xFFFFFF00u | (uint32_t)srcRow[x];
            }
        }
    }
    __asm__ __volatile__("eieio" ::: "memory");
    ps3RsxEnsureFifoSpace(4096);
    rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
}

void GfxRenderingAPIRSX::SetSamplerParameters(int sampler, bool linear_filter, uint32_t cms, uint32_t cmt) {
    if (sampler < 0 || sampler > 1) {
        return;
    }
    uint32_t texId = g_boundTex[sampler];
    if (texId == 0 || texId >= RSX_MAX_TEXTURES) {
        return;
    }
    g_textures[texId].linearFilter = linear_filter ? 1 : 0;
    g_textures[texId].cms = cms;
    g_textures[texId].cmt = cmt;
}

void GfxRenderingAPIRSX::SetDepthTestAndMask(bool depth_test, bool z_upd) {
    ps3RsxEnsureFifoSpace(4096);
    mCurrentDepthTest = depth_test ? 1 : 0;
    mCurrentDepthMask = z_upd ? 1 : 0;
    rsxSetDepthTestEnable(g_gcmCtx, (depth_test || z_upd) ? GCM_TRUE : GCM_FALSE);
    rsxSetDepthFunc(g_gcmCtx, depth_test ? (mCurrentZmodeDecal ? GCM_LEQUAL : GCM_LESS) : GCM_ALWAYS);
    rsxSetDepthWriteEnable(g_gcmCtx, z_upd ? GCM_TRUE : GCM_FALSE);
}

void GfxRenderingAPIRSX::SetZmodeDecal(bool decal) {
    ps3RsxEnsureFifoSpace(4096);
    mCurrentZmodeDecal = decal ? 1 : 0;
    if (mCurrentDepthTest) {
        rsxSetDepthFunc(g_gcmCtx, decal ? GCM_LEQUAL : GCM_LESS);
    }
    if (decal) {
        rsxSetPolygonOffsetFillEnable(g_gcmCtx, GCM_TRUE);
        rsxSetPolygonOffset(g_gcmCtx, -2.0f, -2.0f);
    } else {
        rsxSetPolygonOffsetFillEnable(g_gcmCtx, GCM_FALSE);
        rsxSetPolygonOffset(g_gcmCtx, 0.0f, 0.0f);
    }
}

void GfxRenderingAPIRSX::SetViewport(int x, int y, int width, int height) {
    ps3RsxEnsureFifoSpace(4096);
    int targetH = (!rsxIsScreenFb(g_activeFbId) && g_activeFbId < (int)g_framebuffers.size())
                      ? (int)g_framebuffers[g_activeFbId].height
                      : (int)g_displayHeight;
    g_vpX = x;
    g_vpY = targetH - y - height;
    g_vpW = width;
    g_vpH = height;

    static int s_vpLogs = 0;
    if (s_vpLogs < 6) {
        s_vpLogs++;
        ps3BootTraceFmt("rsx: vp#%d fb=%d raw=(%d,%d,%d,%d) tH=%d -> (%d,%d,%d,%d)",
                        s_vpLogs, g_activeFbId, x, y, width, height, targetH, g_vpX, g_vpY, g_vpW, g_vpH);
    }

    if (rsxIsScreenFb(g_activeFbId) && g_overscanPct < 100) {
        float s = (float)g_overscanPct * 0.01f;
        float padX = (float)g_displayWidth * (1.0f - s) * 0.5f;
        float padY = (float)g_displayHeight * (1.0f - s) * 0.5f;
        int ox = (int)(padX + (float)g_vpX * s);
        int oy = (int)(padY + (float)g_vpY * s);
        int ow = (int)((float)g_vpW * s);
        int oh = (int)((float)g_vpH * s);
        rsxApplyViewport(ox, oy, ow, oh);
    } else {
        rsxApplyViewport(g_vpX, g_vpY, g_vpW, g_vpH);
    }
}

void GfxRenderingAPIRSX::SetScissor(int x, int y, int width, int height) {
    int targetW = (!rsxIsScreenFb(g_activeFbId) && g_activeFbId < (int)g_framebuffers.size())
                      ? (int)g_framebuffers[g_activeFbId].width
                      : (int)g_displayWidth;
    int targetH = (!rsxIsScreenFb(g_activeFbId) && g_activeFbId < (int)g_framebuffers.size())
                      ? (int)g_framebuffers[g_activeFbId].height
                      : (int)g_displayHeight;
    int sy = targetH - y - height;
    int sx = x;
    int sw = width;
    int sh = height;

    if (rsxIsScreenFb(g_activeFbId) && g_overscanPct < 100) {
        float s = (float)g_overscanPct * 0.01f;
        float padX = (float)g_displayWidth * (1.0f - s) * 0.5f;
        float padY = (float)g_displayHeight * (1.0f - s) * 0.5f;
        sx = (int)(padX + (float)sx * s);
        sy = (int)(padY + (float)sy * s);
        sw = (int)((float)sw * s);
        sh = (int)((float)sh * s);
    }

    if (sx < 0) { sw += sx; sx = 0; }
    if (sy < 0) { sh += sy; sy = 0; }
    if (sx + sw > targetW) sw = targetW - sx;
    if (sy + sh > targetH) sh = targetH - sy;
    if (sw < 0) sw = 0;
    if (sh < 0) sh = 0;
    static int s_scLogs = 0;
    if (s_scLogs < 6) {
        s_scLogs++;
        ps3BootTraceFmt("rsx: sc#%d fb=%d raw=(%d,%d,%d,%d) t=(%d,%d) -> (%d,%d,%d,%d)",
                        s_scLogs, g_activeFbId, x, y, width, height, targetW, targetH, sx, sy, sw, sh);
    }
    g_scX = sx;
    g_scY = sy;
    g_scW = (uint32_t)sw;
    g_scH = (uint32_t)sh;
    ps3RsxEnsureFifoSpace(4096);
    rsxSetScissor(g_gcmCtx, (u16)sx, (u16)sy, (u16)sw, (u16)sh);
}

void GfxRenderingAPIRSX::SetUseAlpha(bool useAlpha) {
    ps3RsxEnsureFifoSpace(4096);
    g_currentBlendEnable = useAlpha ? 1 : 0;
    if (useAlpha) {
        rsxSetBlendEnable(g_gcmCtx, GCM_TRUE);
        rsxSetBlendFunc(g_gcmCtx, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA);
        rsxSetBlendEquation(g_gcmCtx, GCM_FUNC_ADD, GCM_FUNC_ADD);
    } else {
        rsxSetBlendEnable(g_gcmCtx, GCM_FALSE);
    }
}

static uint8_t rsxConvertWrap(uint32_t cm) {
    if ((cm & G_TX_CLAMP) && (cm & G_TX_MIRROR)) {
        return GCM_TEXTURE_MIRROR_ONCE_CLAMP_TO_EDGE;
    }
    if (cm & G_TX_CLAMP) {
        return GCM_TEXTURE_CLAMP_TO_EDGE;
    }
    if (cm & G_TX_MIRROR) {
        return GCM_TEXTURE_MIRRORED_REPEAT;
    }
    return GCM_TEXTURE_REPEAT;
}

static void rsxClipTriAgainstMinW(const float* v0, const float* v1, const float* v2,
                                  uint32_t fpv, float wMin, std::vector<float>& out) {
    static std::vector<float> s_poly;
    s_poly.resize(4u * fpv);
    const float* inVerts[3] = { v0, v1, v2 };
    uint32_t outCount = 0;
    for (uint32_t e = 0; e < 3u; ++e) {
        const float* prev = inVerts[(e + 2u) % 3u];
        const float* cur = inVerts[e];
        float dPrev = prev[3] - wMin;
        float dCur = cur[3] - wMin;
        if (dPrev >= 0.0f && dCur >= 0.0f) {
            memcpy(&s_poly[outCount * fpv], cur, fpv * sizeof(float));
            outCount++;
        } else if (dPrev >= 0.0f && dCur < 0.0f) {
            float t = dPrev / (dPrev - dCur);
            float* dst = &s_poly[outCount * fpv];
            for (uint32_t k = 0; k < fpv; ++k) {
                dst[k] = prev[k] + t * (cur[k] - prev[k]);
            }
            dst[3] = wMin;
            outCount++;
        } else if (dPrev < 0.0f && dCur >= 0.0f) {
            float t = dPrev / (dPrev - dCur);
            float* dst = &s_poly[outCount * fpv];
            for (uint32_t k = 0; k < fpv; ++k) {
                dst[k] = prev[k] + t * (cur[k] - prev[k]);
            }
            dst[3] = wMin;
            outCount++;
            memcpy(&s_poly[outCount * fpv], cur, fpv * sizeof(float));
            outCount++;
        }
    }
    if (outCount == 3u) {
        size_t base = out.size();
        out.resize(base + 3u * fpv);
        memcpy(&out[base], &s_poly[0], 3u * fpv * sizeof(float));
    } else if (outCount == 4u) {
        size_t base = out.size();
        out.resize(base + 6u * fpv);
        memcpy(&out[base + 0u * fpv], &s_poly[0u * fpv], fpv * sizeof(float));
        memcpy(&out[base + 1u * fpv], &s_poly[1u * fpv], fpv * sizeof(float));
        memcpy(&out[base + 2u * fpv], &s_poly[2u * fpv], fpv * sizeof(float));
        memcpy(&out[base + 3u * fpv], &s_poly[0u * fpv], fpv * sizeof(float));
        memcpy(&out[base + 4u * fpv], &s_poly[2u * fpv], fpv * sizeof(float));
        memcpy(&out[base + 5u * fpv], &s_poly[3u * fpv], fpv * sizeof(float));
    }
}

void GfxRenderingAPIRSX::DrawTriangles(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) {
    if (!g_curShader || buf_vbo_len == 0 || buf_vbo_num_tris == 0) {
        return;
    }
    uint32_t numVerts = (uint32_t)(buf_vbo_num_tris * 3);
    if (numVerts == 0u) {
        return;
    }
    uint32_t floatsPerVert = (uint32_t)(buf_vbo_len / numVerts);
    if (floatsPerVert < 4u) {
        return;
    }

    const float* activeVbo = buf_vbo;
    size_t activeLen = buf_vbo_len;
    size_t activeTris = buf_vbo_num_tris;
    static std::vector<float> s_clipVbo;
    const float wClipMin = 0.001f;
    bool needClipW = false;
    for (uint32_t i = 0; i < numVerts; ++i) {
        if (buf_vbo[i * floatsPerVert + 3u] < wClipMin) {
            needClipW = true;
            break;
        }
    }
    if (needClipW) {
        s_clipVbo.clear();
        for (size_t t = 0; t < buf_vbo_num_tris; ++t) {
            const float* tv = buf_vbo + (t * 3u * floatsPerVert);
            float w0 = tv[3u];
            float w1 = tv[floatsPerVert + 3u];
            float w2 = tv[2u * floatsPerVert + 3u];
            if (w0 >= wClipMin && w1 >= wClipMin && w2 >= wClipMin) {
                size_t base = s_clipVbo.size();
                s_clipVbo.resize(base + 3u * floatsPerVert);
                memcpy(&s_clipVbo[base], tv, 3u * floatsPerVert * sizeof(float));
            } else if (w0 >= wClipMin || w1 >= wClipMin || w2 >= wClipMin) {
                rsxClipTriAgainstMinW(tv, tv + floatsPerVert, tv + 2u * floatsPerVert,
                                      floatsPerVert, wClipMin, s_clipVbo);
            }
        }
        if (s_clipVbo.empty()) {
            return;
        }
        activeVbo = s_clipVbo.data();
        activeLen = s_clipVbo.size();
        activeTris = activeLen / (3u * floatsPerVert);
        numVerts = (uint32_t)(activeTris * 3u);
    }

    g_perfWindowVerts += numVerts;
    ps3WdSet(40, g_frameCount, g_drawsThisFrame, "RSX_DrawTri");
    static int s_first3dDraw = 0;
    if (!s_first3dDraw) {
        s_first3dDraw = 1;
        ps3BootTraceFmt("rsx: first 3d draw tris=%u len=%u fb=%d",
                        (unsigned)activeTris, (unsigned)activeLen, g_activeFbId);
    }
    static int s_first2Cyc = 0;
    if (!s_first2Cyc && g_curShader->cc.opt_2cyc) {
        s_first2Cyc = 1;
        ps3BootTraceFmt("rsx: first 2cyc f=%u tris=%u fb=%d",
                        (unsigned)g_frameCount, (unsigned)activeTris, g_activeFbId);
    }
    static int s_firstBigDraw = 0;
    if (!s_firstBigDraw && activeTris > 2 && activeLen >= 4) {
        s_firstBigDraw = 1;
        uint32_t bt0 = g_curShader->cc.usedTextures[0] ? g_boundTex[0] : 0u;
        uint16_t tw = (bt0 > 0 && bt0 < RSX_MAX_TEXTURES) ? g_textures[bt0].width : 0u;
        uint16_t th = (bt0 > 0 && bt0 < RSX_MAX_TEXTURES) ? g_textures[bt0].height : 0u;
        ps3BootTraceFmt("rsx: first big draw f=%u tris=%u len=%u fb=%d t0=%u(%ux%u) t1=%u id0=0x%llx alp=%d m0=(%d,%d,%d,%d) v0=(%d,%d,%d,%d)",
                        (unsigned)g_frameCount, (unsigned)activeTris, (unsigned)activeLen, g_activeFbId,
                        (unsigned)bt0, (unsigned)tw, (unsigned)th,
                        g_curShader->cc.usedTextures[1] ? (unsigned)g_boundTex[1] : 0u,
                        (unsigned long long)g_curShader->shader_id0,
                        g_curShader->cc.opt_alpha ? 1 : 0,
                        (int)g_curShader->misc0[0], (int)g_curShader->misc0[1],
                        (int)g_curShader->misc0[2], (int)g_curShader->misc0[3],
                        (int)(activeVbo[0] * 100.0f), (int)(activeVbo[1] * 100.0f),
                        (int)(activeVbo[2] * 100.0f), (int)(activeVbo[3] * 100.0f));
    }
    ps3RsxEnsureFifoSpace(8192);

    if (rsxIsScreenFb(g_activeFbId)) {
        g_drewToScreenThisFrame = 1;
    } else if (g_activeFbId >= 3 && g_activeFbId < (int)g_framebuffers.size()) {
        g_framebuffers[g_activeFbId].dirty = true;
    }

    static int s_largeVertLog = 0;
    if (!s_largeVertLog && numVerts > 2046u) {
        s_largeVertLog = 1;
        if (g_frameCount <= 120u) {
            ps3BootTraceFmt("rsx: large draw f=%u verts=%u", (unsigned)g_frameCount, (unsigned)numVerts);
        }
    }
    uint32_t strideBytes = floatsPerVert * sizeof(float);
    uint32_t totalBytes = (uint32_t)(activeLen * sizeof(float));

    uint32_t alignedPos = (g_vtxPoolPos + 63u) & ~63u;
    if (alignedPos + totalBytes > RSX_VTX_POOL_SIZE) {
        g_vtxWrapCount++;
        static int s_vtxWraps = 0;
        if (g_frameCount <= 120u && s_vtxWraps < 2) {
            s_vtxWraps++;
            ps3BootTraceFmt("rsx: vtx wrap #%d f=%u pos=%u add=%u",
                            s_vtxWraps, (unsigned)g_frameCount, (unsigned)alignedPos, (unsigned)totalBytes);
        }
        rsxWaitIdle();
        alignedPos = 0;
        rsxInvalidateVertexCache(g_gcmCtx);
    }
    uint8_t* dstVtx = g_vtxPool[g_curFb] + alignedPos;
    uint32_t vtxOffset = g_vtxPoolBaseOffset[g_curFb] + alignedPos;
    g_vtxPoolPos = alignedPos + totalBytes;

    rsxWriteWords(dstVtx, activeVbo, totalBytes);

    if (g_loadedVpKind != 1) {
        rsxLoadVertexProgram(g_gcmCtx, g_f3dVp, g_f3dVpUcode);
        g_loadedVpKind = 1;
    }

    uint16_t curAttrMask = 0x0001u;
    uint32_t curOff = 0;
    rsxBindVertexArrayAttrib(g_gcmCtx, 0, 0, vtxOffset + curOff, strideBytes, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
    curOff += 4 * sizeof(float);

    for (int t = 0; t < 2; ++t) {
        if (g_curShader->cc.usedTextures[t]) {
            int uvAttr = (t == 0) ? 1 : 4;
            rsxBindVertexArrayAttrib(g_gcmCtx, uvAttr, 0, vtxOffset + curOff, strideBytes, 2, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            curAttrMask |= (uint16_t)(1u << uvAttr);
            curOff += 2 * sizeof(float);
            if (g_curShader->cc.clamp[t][0]) {
                int sAttr = (t == 0) ? 2 : 5;
                rsxBindVertexArrayAttrib(g_gcmCtx, sAttr, 0, vtxOffset + curOff, strideBytes, 1, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
                curAttrMask |= (uint16_t)(1u << sAttr);
                curOff += 1 * sizeof(float);
            }
            if (g_curShader->cc.clamp[t][1]) {
                int tAttr = (t == 0) ? 3 : 6;
                rsxBindVertexArrayAttrib(g_gcmCtx, tAttr, 0, vtxOffset + curOff, strideBytes, 1, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
                curAttrMask |= (uint16_t)(1u << tAttr);
                curOff += 1 * sizeof(float);
            }
        }
    }

    if (g_curShader->cc.opt_fog) {
        rsxBindVertexArrayAttrib(g_gcmCtx, 7, 0, vtxOffset + curOff, strideBytes, 4, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        curAttrMask |= (uint16_t)(1u << 7);
        curOff += 4 * sizeof(float);
    }

    float grayVal[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    if (g_curShader->cc.opt_grayscale) {
        const float* gsrc = activeVbo + (curOff / sizeof(float));
        grayVal[0] = gsrc[0];
        grayVal[1] = gsrc[1];
        grayVal[2] = gsrc[2];
        grayVal[3] = gsrc[3];
        curOff += 4 * sizeof(float);
    }

    int comps = g_curShader->cc.opt_alpha ? 4 : 3;
    for (int i = 0; i < (int)g_curShader->num_inputs && i < 7; ++i) {
        int inAttr = 9 + i;
        rsxBindVertexArrayAttrib(g_gcmCtx, inAttr, 0, vtxOffset + curOff, strideBytes, comps, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
        curAttrMask |= (uint16_t)(1u << inAttr);
        curOff += comps * sizeof(float);
    }

    uint16_t toClearMask = g_boundAttrMask & (uint16_t)~curAttrMask;
    if (toClearMask != 0u) {
        for (int attr = 1; attr < 16; ++attr) {
            if (toClearMask & (1u << attr)) {
                rsxBindVertexArrayAttrib(g_gcmCtx, attr, 0, 0, 0, 0, GCM_VERTEX_DATA_TYPE_F32, GCM_LOCATION_RSX);
            }
        }
    }
    g_boundAttrMask = curAttrMask;

    static int s_drawTrace = 0;
    if (s_drawTrace < 4) {
        s_drawTrace++;
        ps3BootTraceFmt("rsx: draw#%d f=%u tris=%u fpv=%u curF=%u fb=%d z=(%d,%d) id0=0x%llx vOff=0x%x v0=(%d,%d,%d,%d)",
                        s_drawTrace, (unsigned)g_frameCount, (unsigned)activeTris,
                        (unsigned)floatsPerVert, (unsigned)(curOff / sizeof(float)), g_activeFbId,
                        (int)mCurrentDepthTest, (int)mCurrentDepthMask,
                        (unsigned long long)g_curShader->shader_id0, (unsigned)vtxOffset,
                        (int)(activeVbo[0] * 100.0f), (int)(activeVbo[1] * 100.0f),
                        (int)(activeVbo[2] * 100.0f), (int)(activeVbo[3] * 100.0f));
    }

    float clampVal[2][4];
    float texInfo[2][4];
    for (int t = 0; t < 2; ++t) {
        uint32_t tid = g_boundTex[t];
        bool valid = g_curShader->cc.usedTextures[t] && tid > 0 && tid < RSX_MAX_TEXTURES && g_textures[tid].vramPtr != NULL;
        RsxTexture* rt = valid ? &g_textures[tid] : NULL;
        if (rt) {
            rt->lastUsedFrame = g_frameCount + 1;
        }

        clampVal[t][0] = (valid && g_curShader->cc.clamp[t][0]) ? 1.0f : 0.0f;
        clampVal[t][1] = (valid && g_curShader->cc.clamp[t][1]) ? 1.0f : 0.0f;
        clampVal[t][2] = (valid && rt->width > 0) ? (0.5f / (float)rt->width) : 0.0f;
        clampVal[t][3] = (valid && rt->height > 0) ? (0.5f / (float)rt->height) : 0.0f;

        texInfo[t][0] = valid ? 1.0f : 0.0f;
        texInfo[t][1] = valid ? (float)rt->width : 1.0f;
        texInfo[t][2] = valid ? (float)rt->height : 1.0f;
        texInfo[t][3] = 0.0f;

        if (!valid && g_texUnitCache[t].valid) {
            continue;
        }

        bool useSwz = valid && (rt->isSwizzled != 0) && !rt->isFbTex;
        uint32_t hwOffset = valid ? rt->offset : g_zeroTexOffset;
        uint16_t hwWidth = valid ? rt->width : 16;
        uint16_t hwHeight = valid ? rt->height : 16;
        uint32_t hwPitch = valid ? (useSwz ? 0 : rt->pitch) : 64;
        uint8_t hwSwz = useSwz ? 1 : 0;
        uint8_t hwRemap = (valid && rt->isFbTex) ? 1 : 0;
        bool useLin = (g_filterMode != FILTER_NONE) && (!valid || rt->linearFilter != 0);
        uint8_t minF = useLin ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST;
        uint8_t magF = useLin ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST;
        uint8_t ws = valid ? rsxConvertWrap(rt->cms) : GCM_TEXTURE_CLAMP_TO_EDGE;
        uint8_t wt = valid ? rsxConvertWrap(rt->cmt) : GCM_TEXTURE_CLAMP_TO_EDGE;

        RsxTexUnitCache& tc = g_texUnitCache[t];
        if (tc.valid && tc.offset == hwOffset && tc.w == hwWidth && tc.h == hwHeight &&
            tc.pitch == hwPitch && tc.swz == hwSwz && tc.remap == hwRemap &&
            tc.minF == minF && tc.ws == ws && tc.wt == wt) {
            continue;
        }

        gcmTexture hwTex;
        memset(&hwTex, 0, sizeof(hwTex));
        hwTex.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | (useSwz ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN);
        hwTex.mipmap = 1;
        hwTex.dimension = GCM_TEXTURE_DIMS_2D;
        hwTex.cubemap = GCM_FALSE;
        hwTex.remap = hwRemap ? RSX_REMAP_XRGB : RSX_REMAP_RGBA;
        hwTex.width = hwWidth;
        hwTex.height = hwHeight;
        hwTex.depth = 1;
        hwTex.location = GCM_LOCATION_RSX;
        hwTex.pitch = hwPitch;
        hwTex.offset = hwOffset;

        rsxLoadTexture(g_gcmCtx, t, &hwTex);
        rsxTextureControl(g_gcmCtx, t, GCM_TRUE, 0, 0, GCM_TEXTURE_MAX_ANISO_1);
        rsxTextureFilter(g_gcmCtx, t, 0, minF, magF, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
        rsxTextureWrapMode(g_gcmCtx, t, ws, wt, GCM_TEXTURE_CLAMP_TO_EDGE, 0, GCM_TEXTURE_ZFUNC_NEVER, 0);

        tc.valid = 1;
        tc.offset = hwOffset;
        tc.w = hwWidth;
        tc.h = hwHeight;
        tc.pitch = hwPitch;
        tc.swz = hwSwz;
        tc.remap = hwRemap;
        tc.minF = minF;
        tc.ws = ws;
        tc.wt = wt;
    }

    float noiseP0[4] = { g_noiseScale,
                         (g_curShader->misc0[3] != 0.0f) ? (float)(g_noiseFrame & 0xFF) : 0.0f, 0.0f, 0.0f };
    float noiseP1[4] = { 12.9898f, 78.233f, 37.719f, 43758.547f };
    float wrapConsts[4] = { 0.50196f, 0.25098f, 0.49902f, 2.00392f };
    float alphaConsts[4] = { 0.12f, 0.03137f, 1.0f, 1.0f };

    if (g_curShader->specValid && !g_curShader->specDynamic && g_curShader->staticFpOffset != 0u) {
        g_specDraws++;
        if (!g_fpCache.valid || g_fpCache.kind != 2 || g_fpCache.fpOffset != g_curShader->staticFpOffset) {
            rsxLoadFragmentProgramLocation(g_gcmCtx, &g_curShader->specFp, g_curShader->staticFpOffset, GCM_LOCATION_RSX);
            g_fpCache.valid = 1;
            g_fpCache.kind = 2;
            g_fpCache.fpOffset = g_curShader->staticFpOffset;
            g_fpCache.id0 = g_curShader->shader_id0;
            g_fpCache.id1 = g_curShader->shader_id1;
        }
    } else if (g_curShader->specValid && g_curShader->specSize <= sizeof(g_fpStageBuf)) {
        g_specDraws++;
        int sameFp = g_fpCache.valid && g_fpCache.kind == 3 &&
                     g_fpCache.id0 == g_curShader->shader_id0 &&
                     g_fpCache.id1 == g_curShader->shader_id1 &&
                     (!g_curShader->specUsesClamp[0] || (g_fpCache.clampv[0][2] == clampVal[0][2] && g_fpCache.clampv[0][3] == clampVal[0][3])) &&
                     (!g_curShader->specUsesClamp[1] || (g_fpCache.clampv[1][2] == clampVal[1][2] && g_fpCache.clampv[1][3] == clampVal[1][3])) &&
                     (!g_curShader->specUsesNoise || memcmp(g_fpCache.noise0, noiseP0, sizeof(noiseP0)) == 0) &&
                     (!g_curShader->specUsesGray || memcmp(g_fpCache.gray, grayVal, sizeof(grayVal)) == 0);
        if (!sameFp) {
            uint32_t alignPos = (g_fpPoolPos + 127u) & ~127u;
            if (alignPos + g_curShader->specSize > RSX_FP_POOL_SIZE) {
                g_fpWrapCount++;
                rsxWaitIdle();
                alignPos = 0;
            }
            uint32_t dstOffset = g_fpPoolBaseOffset[g_curFb] + alignPos;
            uint8_t* dstUcode = g_fpPool[g_curFb] + alignPos;
            g_fpPoolPos = alignPos + g_curShader->specSize;

            memcpy(g_fpStageBuf, g_curShader->specUcode, g_curShader->specSize);
            auto patchQw = [&](int16_t qw, const float v[4]) {
                if (qw < 0 || ((uint32_t)qw * 16u + 16u) > g_curShader->specSize) return;
                uint32_t raw[4];
                memcpy(raw, v, 16);
                uint32_t swapped[4];
                for (int k = 0; k < 4; ++k) {
                    swapped[k] = (raw[k] << 16) | (raw[k] >> 16);
                }
                memcpy(g_fpStageBuf + ((uint32_t)qw * 16u), swapped, 16);
            };
            for (int t = 0; t < 2; ++t) {
                if (g_curShader->specClampQword[t] >= 0) {
                    float cv[4] = { clampVal[t][2], clampVal[t][3], 0.0f, 0.0f };
                    patchQw(g_curShader->specClampQword[t], cv);
                }
            }
            if (g_curShader->specNoiseQword >= 0) {
                patchQw(g_curShader->specNoiseQword, noiseP0);
            }
            if (g_curShader->specGrayQword >= 0) {
                patchQw(g_curShader->specGrayQword, grayVal);
            }
            rsxWriteWords(dstUcode, g_fpStageBuf, g_curShader->specSize);
            rsxLoadFragmentProgramLocation(g_gcmCtx, &g_curShader->specFp, dstOffset, GCM_LOCATION_RSX);

            g_fpCache.valid = 1;
            g_fpCache.kind = 3;
            g_fpCache.fpOffset = dstOffset;
            g_fpCache.id0 = g_curShader->shader_id0;
            g_fpCache.id1 = g_curShader->shader_id1;
            memcpy(g_fpCache.clampv, clampVal, sizeof(clampVal));
            memcpy(g_fpCache.texinfo, texInfo, sizeof(texInfo));
            memcpy(g_fpCache.noise0, noiseP0, sizeof(noiseP0));
            memcpy(g_fpCache.gray, grayVal, sizeof(grayVal));
        }
    } else {
        g_fallbackDraws++;
        if (g_frameCount <= 120u && g_fallbackDraws <= 4u) {
            ps3BootTraceFmt("shader: fallback f=%u id0=0x%llx id1=0x%llx specV=%d dyn=%d sz=%u",
                            (unsigned)g_frameCount,
                            (unsigned long long)g_curShader->shader_id0,
                            (unsigned long long)g_curShader->shader_id1,
                            g_curShader->specValid ? 1 : 0,
                            g_curShader->specDynamic ? 1 : 0,
                            (unsigned)g_curShader->specSize);
        }
        int fpKind = g_curShader->cc.opt_2cyc ? 1 : 0;
        int sameFp = g_fpCache.valid && g_fpCache.kind == fpKind && g_fpCache.id0 == g_curShader->shader_id0 &&
                     g_fpCache.id1 == g_curShader->shader_id1 &&
                     memcmp(g_fpCache.clampv, clampVal, sizeof(clampVal)) == 0 &&
                     memcmp(g_fpCache.texinfo, texInfo, sizeof(texInfo)) == 0 &&
                     memcmp(g_fpCache.noise0, noiseP0, sizeof(noiseP0)) == 0 &&
                     memcmp(g_fpCache.gray, grayVal, sizeof(grayVal)) == 0;

        if (!sameFp) {
            uint32_t fpSize = g_curShader->cc.opt_2cyc ? g_f3d2FpSize : g_f3d1FpSize;
            uint32_t alignPos = (g_fpPoolPos + 127u) & ~127u;
            if (alignPos + fpSize > RSX_FP_POOL_SIZE) {
                g_fpWrapCount++;
                static int s_fpWraps = 0;
                if (g_frameCount <= 120u && s_fpWraps < 2) {
                    s_fpWraps++;
                    ps3BootTraceFmt("rsx: fp wrap #%d f=%u pos=%u sz=%u",
                                    s_fpWraps, (unsigned)g_frameCount, (unsigned)alignPos, (unsigned)fpSize);
                }
                rsxWaitIdle();
                alignPos = 0;
            }
            g_fpParamOffset = g_fpPoolBaseOffset[g_curFb] + alignPos;
        }

        if (!sameFp && !g_curShader->cc.opt_2cyc) {
            rsxFragmentProgram* fpWork = g_f3d1Fp;
            uint32_t poolPos = g_fpParamOffset - g_fpPoolBaseOffset[g_curFb];
            uint8_t* dstUcode = g_fpPool[g_curFb] + poolPos;
            uint32_t dstOffset = g_fpParamOffset;
            g_fpPoolPos = poolPos + g_f3d1FpSize;

            if (g_f3d1FpSize <= sizeof(g_fpStageBuf)) {
                memcpy(g_fpStageBuf, g_f3d1FpUcode, g_f3d1FpSize);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1Clamp[0], clampVal[0]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1Clamp[1], clampVal[1]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1TexInfo[0], texInfo[0]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1TexInfo[1], texInfo[1]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1NoiseP0, noiseP0);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1NoiseP1, noiseP1);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1Misc0, g_curShader->misc0);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1Misc1, g_curShader->misc1);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1WrapConsts, wrapConsts);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1AlphaConsts, alphaConsts);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1GrayColor, grayVal);
                for (int i = 0; i < 28; ++i) {
                    rsxPatchFpConst4(g_fpStageBuf, g_f3d1FpSize, fpWork, g_f1Cyc0[i], g_curShader->cyc_consts[0][i]);
                }
                rsxWriteWords(dstUcode, g_fpStageBuf, g_f3d1FpSize);
            }

            rsxLoadFragmentProgramLocation(g_gcmCtx, fpWork, dstOffset, GCM_LOCATION_RSX);
        } else if (!sameFp) {
            rsxFragmentProgram* fpWork = g_f3d2Fp;
            uint32_t poolPos = g_fpParamOffset - g_fpPoolBaseOffset[g_curFb];
            uint8_t* dstUcode = g_fpPool[g_curFb] + poolPos;
            uint32_t dstOffset = g_fpParamOffset;
            g_fpPoolPos = poolPos + g_f3d2FpSize;

            if (g_f3d2FpSize <= sizeof(g_fpStageBuf)) {
                memcpy(g_fpStageBuf, g_f3d2FpUcode, g_f3d2FpSize);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Clamp[0], clampVal[0]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Clamp[1], clampVal[1]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2TexInfo[0], texInfo[0]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2TexInfo[1], texInfo[1]);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2NoiseP0, noiseP0);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2NoiseP1, noiseP1);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Misc0, g_curShader->misc0);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Misc1, g_curShader->misc1);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2WrapConsts, wrapConsts);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2AlphaConsts, alphaConsts);
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2GrayColor, grayVal);
                for (int i = 0; i < 28; ++i) {
                    rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Cyc0[i], g_curShader->cyc_consts[0][i]);
                    rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Cyc1[i], g_curShader->cyc_consts[1][i]);
                }
                rsxPatchFpConst4(g_fpStageBuf, g_f3d2FpSize, fpWork, g_f2Cyc2Flag, g_curShader->cyc2_flag);
                rsxWriteWords(dstUcode, g_fpStageBuf, g_f3d2FpSize);
            }

            rsxLoadFragmentProgramLocation(g_gcmCtx, fpWork, dstOffset, GCM_LOCATION_RSX);
        }

        if (!sameFp) {
            g_fpCache.valid = 1;
            g_fpCache.kind = fpKind;
            g_fpCache.fpOffset = g_fpParamOffset;
            g_fpCache.id0 = g_curShader->shader_id0;
            g_fpCache.id1 = g_curShader->shader_id1;
            memcpy(g_fpCache.clampv, clampVal, sizeof(clampVal));
            memcpy(g_fpCache.texinfo, texInfo, sizeof(texInfo));
            memcpy(g_fpCache.noise0, noiseP0, sizeof(noiseP0));
            memcpy(g_fpCache.gray, grayVal, sizeof(grayVal));
        }
    }

    rsxDrawVertexArray(g_gcmCtx, GCM_TYPE_TRIANGLES, 0, numVerts);

    g_drawsThisFrame++;
    if ((g_drawsThisFrame & 255u) == 255u) {
        rsxFlushBuffer(g_gcmCtx);
    }
}

void GfxRenderingAPIRSX::Init() {
    ps3RsxInitContext();
    auto ctx = Ship::Context::GetRawInstance();
    if (ctx && ctx->GetWindow() && ctx->GetWindow()->GetGui()) {
        auto gui = std::dynamic_pointer_cast<Fast::Fast3dGui>(ctx->GetWindow()->GetGui());
        if (gui) {
            GuiWindowInitData windowImpl;
            memset(&windowImpl, 0, sizeof(windowImpl));
            windowImpl.Backend = WindowBackend::FAST3D_SDL_OPENGL;
            gui->Init(windowImpl);
            ps3BootTrace("rsx: Fast3dGui::Init ok");
        }
    }
}

void GfxRenderingAPIRSX::OnResize() {
}

void GfxRenderingAPIRSX::StartFrame() {
    rsxWaitForPrevFrameLabel();
    g_inGameStartFrame = 1;
    g_frameStartUs = rsxGetTimeUs();
    g_curFrameCpuUs = 0;
    g_curFrameTexUp = 0;
    ps3RsxEnsureFifoSpace(0x10000u);
    g_noiseFrame++;
    g_activeFbId = 0;
    g_drewToScreenThisFrame = 0;
    g_drawsThisFrame = 0;
    g_loadedVpKind = 0;
    g_boundAttrMask = 0xFFFFu;
    rsxInvalidateTexUnitCache();
    g_fpCache.valid = 0;
    g_fpCache.fpOffset = 0;
    static const float kDefAttr[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    for (int attr = 1; attr < 16; ++attr) {
        if (attr != 8) {
            rsxDrawVertex4f(g_gcmCtx, attr, kDefAttr);
        }
    }
    rsxBindScreenSurface();
    rsxApplyBaseState(false, true, mCurrentZmodeDecal != 0, false);
    rsxApplyViewport(0, 0, (int)g_displayWidth, (int)g_displayHeight);
    g_scX = 0;
    g_scY = 0;
    g_scW = g_displayWidth;
    g_scH = g_displayHeight;
    rsxSetScissor(g_gcmCtx, 0, 0, g_displayWidth, g_displayHeight);
    rsxSetClearColor(g_gcmCtx, 0xFF000000);
    rsxSetClearDepthStencil(g_gcmCtx, 0xFFFFFF00);
    rsxClearSurface(g_gcmCtx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_Z | GCM_CLEAR_S);
    rsxApplyBaseState(mCurrentDepthTest != 0, mCurrentDepthMask != 0, mCurrentZmodeDecal != 0, g_currentBlendEnable != 0);
    rsxInvalidateVertexCache(g_gcmCtx);
    rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
}

void GfxRenderingAPIRSX::EndFrame() {
    if (g_rsxReady) {
        uint64_t now = rsxGetTimeUs();
        if (g_frameStartUs != 0 && now > g_frameStartUs) {
            uint64_t cpuUs = now - g_frameStartUs;
            g_curFrameCpuUs = (uint32_t)((cpuUs > 9999999ULL) ? 9999999ULL : cpuUs);
            g_perfWindowCpuUs += cpuUs;
        }
        rsxFlushBuffer(g_gcmCtx);
    }
}

void GfxRenderingAPIRSX::FinishRender() {
    if (g_rsxReady) {
        rsxFlushBuffer(g_gcmCtx);
    }
}

int GfxRenderingAPIRSX::CreateFramebuffer() {
    RsxFramebuffer fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = g_displayWidth;
    fb.height = g_displayHeight;
    fb.pitch = g_colorPitch;
    fb.texId = NewTexture();
    int id = (int)g_framebuffers.size();
    g_framebuffers.push_back(fb);
    return id;
}

void GfxRenderingAPIRSX::UpdateFramebufferParameters(int fb_id, uint32_t width, uint32_t height, uint32_t msaa_level,
                                                     bool opengl_invertY, bool render_target, bool has_depth_buffer,
                                                     bool can_extract_depth) {
    (void)msaa_level;
    (void)render_target;
    (void)has_depth_buffer;
    (void)can_extract_depth;
    if (fb_id < 0 || fb_id >= (int)g_framebuffers.size()) {
        return;
    }
    if (width == 0) width = g_displayWidth;
    if (height == 0) height = g_displayHeight;
    if (width > g_displayWidth) width = g_displayWidth;
    if (height > g_displayHeight) height = g_displayHeight;

    RsxFramebuffer& fb = g_framebuffers[fb_id];
    fb.invertY = opengl_invertY;
    if (rsxIsScreenFb(fb_id)) {
        fb.width = g_displayWidth;
        fb.height = g_displayHeight;
        fb.pitch = g_colorPitch;
        return;
    }

    uint32_t pitch = (width * 4u + 63u) & ~63u;
    if (fb.colorPtr == NULL || fb.width != width || fb.height != height || fb.pitch != pitch) {
        if (fb.colorPtr != NULL) {
            uint32_t usedFrame = (fb.texId > 0 && fb.texId < RSX_MAX_TEXTURES) ? g_textures[fb.texId].lastUsedFrame : 0;
            rsxDeferredFree(fb.colorPtr, usedFrame);
            fb.colorPtr = NULL;
        }
        fb.colorPtr = (uint32_t*)rsxMemalign(128, height * pitch);
        if (fb.colorPtr != NULL) {
            rsxAddressToOffset(fb.colorPtr, &fb.colorOffset);
        }
        fb.width = width;
        fb.height = height;
        fb.pitch = pitch;

        if (fb.texId > 0 && fb.texId < RSX_MAX_TEXTURES) {
            RsxTexture& rt = g_textures[fb.texId];
            rt.vramPtr = fb.colorPtr;
            rt.offset = fb.colorOffset;
            rt.capacity = height * pitch;
            rt.width = (uint16_t)width;
            rt.height = (uint16_t)height;
            rt.pitch = pitch;
            rt.linearFilter = 1;
            rt.cms = G_TX_CLAMP;
            rt.cmt = G_TX_CLAMP;
            rt.allocated = 1;
            rt.isFbTex = 1;
            rt.isSwizzled = 0;
        }
        rsxInvalidateTexUnitCache();
    }
}

void GfxRenderingAPIRSX::StartDrawToFramebuffer(int fbId, float noiseScale) {
    if (noiseScale != 0.0f) {
        g_noiseScale = 1.0f / noiseScale;
    }
    if (fbId < 0 || fbId >= (int)g_framebuffers.size()) {
        fbId = 0;
    }
    static int s_offFbLogs = 0;
    if (fbId >= 3 && g_frameCount <= 120u && s_offFbLogs < 3) {
        s_offFbLogs++;
        ps3BootTraceFmt("rsx: offscreen#%d f=%u fb=%d", s_offFbLogs, (unsigned)g_frameCount, fbId);
    }
    if (g_activeFbId != fbId) {
        bool leavingOffscreen = (g_activeFbId >= 3 && g_activeFbId < (int)g_framebuffers.size());
        g_activeFbId = fbId;
        ps3RsxEnsureFifoSpace(4096);
        if (rsxIsScreenFb(fbId)) {
            rsxBindScreenSurface();
            for (int i = 0; i < 8; ++i) {
                rsxSetViewportClip(g_gcmCtx, i, (u16)g_displayWidth, (u16)g_displayHeight);
            }
        } else {
            rsxBindOffscreenSurface(fbId);
        }
        if (leavingOffscreen) {
            rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
            rsxInvalidateTexUnitCache();
        }
    }
}

void GfxRenderingAPIRSX::CopyFramebuffer(int fbDstId, int fbSrcId, int srcX0, int srcY0, int srcX1, int srcY1,
                                         int dstX0, int dstY0, int dstX1, int dstY1) {
    if (fbDstId < 0 || fbDstId >= (int)g_framebuffers.size() ||
        fbSrcId < 0 || fbSrcId >= (int)g_framebuffers.size()) {
        return;
    }
    bool srcIsScreen = rsxIsScreenFb(fbSrcId);
    bool dstIsScreen = rsxIsScreenFb(fbDstId);
    if (srcIsScreen && dstIsScreen) {
        return;
    }

    uint32_t srcOffset = srcIsScreen ? g_colorOffsets[g_curFb] : g_framebuffers[fbSrcId].colorOffset;
    uint32_t srcW = srcIsScreen ? g_displayWidth : g_framebuffers[fbSrcId].width;
    uint32_t srcH = srcIsScreen ? g_displayHeight : g_framebuffers[fbSrcId].height;
    uint32_t srcPitch = srcIsScreen ? g_colorPitch : g_framebuffers[fbSrcId].pitch;

    uint32_t dstOffset = dstIsScreen ? g_colorOffsets[g_curFb] : g_framebuffers[fbDstId].colorOffset;
    uint32_t dstW = dstIsScreen ? g_displayWidth : g_framebuffers[fbDstId].width;
    uint32_t dstH = dstIsScreen ? g_displayHeight : g_framebuffers[fbDstId].height;
    uint32_t dstPitch = dstIsScreen ? g_colorPitch : g_framebuffers[fbDstId].pitch;

    if ((!srcIsScreen && g_framebuffers[fbSrcId].colorPtr == NULL) ||
        (!dstIsScreen && g_framebuffers[fbDstId].colorPtr == NULL)) {
        return;
    }

    int srcSpanW = srcX1 - srcX0;
    int srcSpanH = srcY1 - srcY0;
    int dstSpanW = dstX1 - dstX0;
    int dstSpanH = dstY1 - dstY0;
    if (srcSpanW <= 0 || srcSpanH <= 0 || dstSpanW <= 0 || dstSpanH <= 0) {
        return;
    }

    if (srcSpanW == dstSpanW && srcSpanH == dstSpanH) {
        int sx = srcX0 < 0 ? 0 : srcX0;
        int sy = srcY0 < 0 ? 0 : srcY0;
        int dx = dstX0 < 0 ? 0 : dstX0;
        int dy = dstY0 < 0 ? 0 : dstY0;
        int copyW = dstSpanW;
        int copyH = dstSpanH;
        if (sx + copyW > (int)srcW) copyW = (int)srcW - sx;
        if (sy + copyH > (int)srcH) copyH = (int)srcH - sy;
        if (dx + copyW > (int)dstW) copyW = (int)dstW - dx;
        if (dy + copyH > (int)dstH) copyH = (int)dstH - dy;
        if (copyW <= 0 || copyH <= 0) {
            return;
        }

        static int s_copyFbLog = 0;
        if (g_frameCount <= 120u && s_copyFbLog < 3) {
            s_copyFbLog++;
            ps3BootTraceFmt("rsx: copyfb#%d f=%u src=%d dst=%d box=(%d,%d,%d,%d)",
                            s_copyFbLog, (unsigned)g_frameCount, fbSrcId, fbDstId,
                            dx, dy, copyW, copyH);
        }
        rsxGpuBlitRect(dstOffset, dstPitch, (uint32_t)dx, (uint32_t)dy,
                       srcOffset, srcPitch, (uint32_t)sx, (uint32_t)sy,
                       (uint32_t)copyW, (uint32_t)copyH);
    } else {
        const uint8_t* srcBase = srcIsScreen ? (const uint8_t*)g_colorBuffers[g_curFb]
                                             : (const uint8_t*)g_framebuffers[fbSrcId].colorPtr;
        uint8_t* dstBase = dstIsScreen ? (uint8_t*)g_colorBuffers[g_curFb]
                                       : (uint8_t*)g_framebuffers[fbDstId].colorPtr;
        if (!srcBase || !dstBase) {
            return;
        }
        rsxWaitIdle();
        int dxStart = dstX0 < 0 ? 0 : dstX0;
        int dyStart = dstY0 < 0 ? 0 : dstY0;
        int dxEnd = dstX1 > (int)dstW ? (int)dstW : dstX1;
        int dyEnd = dstY1 > (int)dstH ? (int)dstH : dstY1;
        for (int dy = dyStart; dy < dyEnd; ++dy) {
            int sy = srcY0 + ((dy - dstY0) * srcSpanH) / dstSpanH;
            if (sy < 0) sy = 0;
            if (sy >= (int)srcH) sy = (int)srcH - 1;
            const uint32_t* sRow = (const uint32_t*)(srcBase + (uint32_t)sy * srcPitch);
            volatile uint32_t* dRow = (volatile uint32_t*)(dstBase + (uint32_t)dy * dstPitch);
            for (int dx = dxStart; dx < dxEnd; ++dx) {
                int sx = srcX0 + ((dx - dstX0) * srcSpanW) / dstSpanW;
                if (sx < 0) sx = 0;
                if (sx >= (int)srcW) sx = (int)srcW - 1;
                dRow[dx] = sRow[sx];
            }
        }
        __asm__ __volatile__("eieio" ::: "memory");
        ps3RsxEnsureFifoSpace(4096);
        rsxInvalidateTextureCache(g_gcmCtx, GCM_INVALIDATE_TEXTURE);
    }
    if (!dstIsScreen) {
        g_framebuffers[fbDstId].dirty = false;
    }
}

void GfxRenderingAPIRSX::ClearFramebuffer(bool color, bool depth) {
    if (rsxIsScreenFb(g_activeFbId) && g_drewToScreenThisFrame) {
        color = false;
    }
    u32 mask = 0;
    if (color) {
        rsxSetClearColor(g_gcmCtx, 0xFF000000);
        mask |= GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A;
    }
    if (depth) {
        rsxSetClearDepthStencil(g_gcmCtx, 0xFFFFFF00);
        mask |= GCM_CLEAR_Z | GCM_CLEAR_S;
    }
    if (mask != 0) {
        ps3RsxEnsureFifoSpace(4096);
        int targetW = (!rsxIsScreenFb(g_activeFbId) && g_activeFbId < (int)g_framebuffers.size())
                          ? (int)g_framebuffers[g_activeFbId].width
                          : (int)g_displayWidth;
        int targetH = (!rsxIsScreenFb(g_activeFbId) && g_activeFbId < (int)g_framebuffers.size())
                          ? (int)g_framebuffers[g_activeFbId].height
                          : (int)g_displayHeight;
        rsxSetScissor(g_gcmCtx, 0, 0, (u16)targetW, (u16)targetH);
        rsxSetDepthWriteEnable(g_gcmCtx, GCM_TRUE);
        rsxClearSurface(g_gcmCtx, mask);
        rsxSetDepthWriteEnable(g_gcmCtx, mCurrentDepthMask ? GCM_TRUE : GCM_FALSE);
        int rx = g_scX < 0 ? 0 : g_scX;
        int ry = g_scY < 0 ? 0 : g_scY;
        int rw = (int)g_scW;
        int rh = (int)g_scH;
        if (rx + rw > targetW) rw = targetW - rx;
        if (ry + rh > targetH) rh = targetH - ry;
        if (rw < 0) rw = 0;
        if (rh < 0) rh = 0;
        rsxSetScissor(g_gcmCtx, (u16)rx, (u16)ry, (u16)rw, (u16)rh);
    }
}

void GfxRenderingAPIRSX::ReadFramebufferToCPU(int fbId, uint32_t width, uint32_t height, uint16_t* rgba16Buf) {
    static int s_readFbLog = 0;
    if (g_frameCount <= 120u && s_readFbLog < 6) {
        s_readFbLog++;
        ps3BootTraceFmt("rsx: readfb#%d f=%u fb=%d w=%u h=%u",
                        s_readFbLog, (unsigned)g_frameCount, fbId, (unsigned)width, (unsigned)height);
    }
    if (!rgba16Buf || width == 0 || height == 0 || fbId < 0 || fbId >= (int)g_framebuffers.size()) {
        return;
    }
    if (!(g_drawsThisFrame == 0 && g_frameLabel && *g_frameLabel == g_frameCount)) {
        rsxWaitIdle();
    }
    bool isScreen = rsxIsScreenFb(fbId);
    const uint32_t* srcPtr = isScreen ? (const uint32_t*)g_colorBuffers[g_curFb] : g_framebuffers[fbId].colorPtr;
    uint32_t srcW = isScreen ? g_displayWidth : g_framebuffers[fbId].width;
    uint32_t srcH = isScreen ? g_displayHeight : g_framebuffers[fbId].height;
    uint32_t srcPitch = isScreen ? g_colorPitch : g_framebuffers[fbId].pitch;
    if (!srcPtr || srcW == 0 || srcH == 0) {
        memset(rgba16Buf, 0, width * height * sizeof(uint16_t));
        return;
    }

    for (uint32_t y = 0; y < height; ++y) {
        uint32_t sy = (y * srcH) / height;
        if (sy >= srcH) sy = srcH - 1;
        const uint32_t* row = (const uint32_t*)((const uint8_t*)srcPtr + sy * srcPitch);
        for (uint32_t x = 0; x < width; ++x) {
            uint32_t sx = (x * srcW) / width;
            if (sx >= srcW) sx = srcW - 1;
            uint32_t argb = row[sx];
            uint8_t r = (uint8_t)(((argb >> 16) & 0xFF) >> 3);
            uint8_t g = (uint8_t)(((argb >> 8) & 0xFF) >> 3);
            uint8_t b = (uint8_t)((argb & 0xFF) >> 3);
            rgba16Buf[y * width + x] = (uint16_t)((r << 11) | (g << 6) | (b << 1) | 1);
        }
    }
}

void GfxRenderingAPIRSX::ResolveMSAAColorBuffer(int fbIdTarger, int fbIdSrc) {
    if (fbIdTarger == fbIdSrc || (rsxIsScreenFb(fbIdTarger) && rsxIsScreenFb(fbIdSrc))) {
        return;
    }
    uint32_t w = (!rsxIsScreenFb(fbIdSrc) && fbIdSrc < (int)g_framebuffers.size()) ? g_framebuffers[fbIdSrc].width : g_displayWidth;
    uint32_t h = (!rsxIsScreenFb(fbIdSrc) && fbIdSrc < (int)g_framebuffers.size()) ? g_framebuffers[fbIdSrc].height : g_displayHeight;
    CopyFramebuffer(fbIdTarger, fbIdSrc, 0, 0, (int)w, (int)h, 0, 0, (int)w, (int)h);
}

std::unordered_map<std::pair<float, float>, uint16_t, hash_pair_ff>
GfxRenderingAPIRSX::GetPixelDepth(int fb_id, const std::set<std::pair<float, float>>& coordinates) {
    (void)fb_id;
    std::unordered_map<std::pair<float, float>, uint16_t, hash_pair_ff> res;
    static int s_depthLog = 0;
    if (!coordinates.empty()) {
        ps3WdSet(45, g_frameCount, (uint32_t)fb_id, "RSX_Depth");
        if (g_frameCount <= 120u && s_depthLog < 2) {
            s_depthLog++;
            ps3BootTraceFmt("rsx: depth#%d f=%u fb=%d n=%u",
                            s_depthLog, (unsigned)g_frameCount, fb_id, (unsigned)coordinates.size());
        }
        if (!(g_drawsThisFrame == 0 && g_frameLabel && *g_frameLabel == g_frameCount)) {
            rsxWaitIdle();
        }
    }
    const uint32_t* depthBase = (const uint32_t*)g_depthBuffer;
    for (const auto& coord : coordinates) {
        int x = (int)coord.first;
        int y = (int)g_displayHeight - 1 - (int)coord.second;
        if (depthBase != NULL && x >= 0 && x < (int)g_displayWidth && y >= 0 && y < (int)g_displayHeight) {
            const uint32_t* row = (const uint32_t*)((const uint8_t*)depthBase + (uint32_t)y * g_depthPitch);
            uint32_t z24s8 = row[x];
            uint16_t z16 = (uint16_t)(((z24s8 >> 18) & 0x3FFFu) << 2);
            res.emplace(coord, z16);
        } else {
            res.emplace(coord, 0xFFFCu);
        }
    }
    return res;
}

void* GfxRenderingAPIRSX::GetFramebufferTextureId(int fbId) {
    if (rsxIsScreenFb(fbId) || fbId < 0 || fbId >= (int)g_framebuffers.size()) {
        return nullptr;
    }
    return (void*)(uintptr_t)g_framebuffers[fbId].texId;
}

void GfxRenderingAPIRSX::SelectTextureFb(int fbId) {
    if (rsxIsScreenFb(fbId) || fbId < 0 || fbId >= (int)g_framebuffers.size()) {
        return;
    }
    SelectTexture(0, g_framebuffers[fbId].texId);
}

void GfxRenderingAPIRSX::DeleteTexture(uint32_t texId) {
    if (texId == 0 || texId >= RSX_MAX_TEXTURES) {
        return;
    }
    for (size_t i = 1; i < g_framebuffers.size(); ++i) {
        if (g_framebuffers[i].texId == texId) {
            return;
        }
    }
    if (g_textures[texId].vramPtr != NULL) {
        rsxDeferredFree(g_textures[texId].vramPtr, g_textures[texId].lastUsedFrame);
        g_textures[texId].vramPtr = NULL;
    }
    memset(&g_textures[texId], 0, sizeof(RsxTexture));
    rsxInvalidateTexUnitCache();
}

void GfxRenderingAPIRSX::SetTextureFilter(FilteringMode mode) {
    g_filterMode = mode;
}

FilteringMode GfxRenderingAPIRSX::GetTextureFilter() {
    return g_filterMode;
}

void GfxRenderingAPIRSX::SetSrgbMode() {
    mSrgbMode = true;
}

ImTextureID GfxRenderingAPIRSX::GetTextureById(int id) {
    return (ImTextureID)(uintptr_t)id;
}

void GfxRenderingAPIRSX::SetCurrentPrimDepth(float depth) {
    mCurrentPrimDepth = depth;
}

extern "C" void ps3RsxDumpSpikeLog(void) {
    char sumMsg[192];
    snprintf(sumMsg, sizeof(sumMsg),
             "rsx: to=%u/%u/%u/%u err=%u tot=%u fifoW=%u vtxW=%u fpW=%u sh=%u",
             (unsigned)g_toFifo, (unsigned)g_toLbl, (unsigned)g_toFlip,
             (unsigned)g_toIdle, (unsigned)g_flipErr, (unsigned)g_spikeTotal,
             (unsigned)g_fifoWraps, (unsigned)g_vtxWrapCount,
             (unsigned)g_fpWrapCount, (unsigned)g_shaderPool.size());
    ps3BootTrace(sumMsg);
    rsxAppendUsbLog(sumMsg);
    uint32_t start = (g_spikeTotal > 32u) ? (g_spikeTotal - 32u) : 0u;
    if (start < g_spikeDumped) {
        start = g_spikeDumped;
    }
    for (uint32_t idx = start; idx < g_spikeTotal; ++idx) {
        const RsxSpikeEntry& s = g_spikeRing[idx & 31u];
        char spMsg[192];
        snprintf(spMsg, sizeof(spMsg),
                 "rsx: spike f=%u dt=%u.%ums cpu=%u.%ums flip=%u.%ums dr=%u tex=%u w=%u/%u/%u st=%u(%s)",
                 (unsigned)s.frame,
                 (unsigned)(s.deltaUs / 1000u), (unsigned)((s.deltaUs % 1000u) / 100u),
                 (unsigned)(s.cpuUs / 1000u), (unsigned)((s.cpuUs % 1000u) / 100u),
                 (unsigned)(s.flipUs / 1000u), (unsigned)((s.flipUs % 1000u) / 100u),
                 (unsigned)s.draws, (unsigned)s.texUp,
                 (unsigned)s.wraps, (unsigned)s.vtxWraps, (unsigned)s.fpWraps,
                 (unsigned)s.stage, s.name);
        ps3BootTrace(spMsg);
        rsxAppendUsbLog(spMsg);
    }
    g_spikeDumped = g_spikeTotal;
}

}
