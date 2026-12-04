#ifndef PS3_HW_H
#define PS3_HW_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PS3_ROOT_DIR      "/dev_hdd0/2ship2harkinian"
#define PS3_SAVES_DIR     "/dev_hdd0/2ship2harkinian/saves"
#define PS3_MODS_DIR      "/dev_hdd0/2ship2harkinian/mods"
#define PS3_LOGS_DIR      "/dev_hdd0/2ship2harkinian/logs"
#define PS3_DATA_DIR      "/dev_hdd0/2ship2harkinian/data"
#define PS3_USRDIR_PATH   "/dev_hdd0/game/SH2HPS300/USRDIR"

#define PS3_BTN_LEFT      (1u << 0)
#define PS3_BTN_DOWN      (1u << 1)
#define PS3_BTN_RIGHT     (1u << 2)
#define PS3_BTN_UP        (1u << 3)
#define PS3_BTN_START     (1u << 4)
#define PS3_BTN_R3        (1u << 5)
#define PS3_BTN_L3        (1u << 6)
#define PS3_BTN_SELECT    (1u << 7)
#define PS3_BTN_SQUARE    (1u << 8)
#define PS3_BTN_CROSS     (1u << 9)
#define PS3_BTN_CIRCLE    (1u << 10)
#define PS3_BTN_TRIANGLE  (1u << 11)
#define PS3_BTN_R1        (1u << 12)
#define PS3_BTN_L1        (1u << 13)
#define PS3_BTN_R2        (1u << 14)
#define PS3_BTN_L2        (1u << 15)

typedef struct Ps3PadState {
    uint32_t buttons;
    uint32_t pressed;
    uint32_t released;
    int16_t lx;
    int16_t ly;
    int16_t rx;
    int16_t ry;
    uint8_t l2_analog;
    uint8_t r2_analog;
    uint8_t connected;
} Ps3PadState;

typedef struct Ps3UserConfig {
    int32_t masterVolume;
    int32_t overscanPercent;
    int32_t texFilter;
    int32_t vsyncEnabled;
    int32_t targetFps;
    int32_t swapSticks;
} Ps3UserConfig;

int ps3HwInit(void);
void ps3HwPoll(void);
void ps3HwPollSysutilOnly(void);
int ps3HwShouldQuit(void);
void ps3HwRequestQuit(void);
void ps3HwShutdown(void);
void ps3HwLog(const char* fmt, ...);

const Ps3UserConfig* ps3ConfigGet(void);
void ps3ConfigSetVolume(int32_t vol);
void ps3ConfigSetOverscan(int32_t pct);
void ps3ConfigSetTexFilter(int32_t filter);
void ps3ConfigSetVsync(int32_t enabled);
void ps3ConfigSetTargetFps(int32_t fps);
void ps3ConfigSetSwapSticks(int32_t swap);
void ps3ConfigSave(void);
void ps3ConfigApplyToEngine(void);

int ps3InputInit(void);
void ps3InputPoll(void);
void ps3InputGetState(int port, Ps3PadState* out);
uint32_t ps3InputConsumePressed(int port);
void ps3InputSuppressUntilReleased(int port, uint32_t mask);
uint32_t ps3InputGetSuppressedMask(int port);
void ps3InputSetRumble(int port, uint8_t smallMotor, uint8_t largeMotor);

int ps3AudioInit(void);
void ps3AudioShutdown(void);
void ps3AudioQueueFloatStereo(const float* samples, uint32_t numFrames);
void ps3AudioQueueS16Resampled(const int16_t* stereoSamples, uint32_t numFrames, uint32_t srcRate);
uint32_t ps3AudioGetBufferedFrames(void);
void ps3AudioClear(void);
void ps3AudioSetVolumePercent(int32_t percent);
int32_t ps3AudioGetVolumePercent(void);

uint32_t ps3RsxGetWidth(void);
uint32_t ps3RsxGetHeight(void);
void ps3RsxSetVsync(int enabled);
void ps3RsxSetOverscanPercent(int pct);
void ps3RsxSetTexFilterOverride(int mode);
void ps3RsxBeginUiFrame(uint32_t clearColorArgb);
void ps3RsxEndUiFrame(void);
void ps3RsxBeginOverlay(void);
void ps3RsxEndOverlay(void);
void ps3RsxDrawRect(float x, float y, float w, float h, uint32_t argb);
void ps3RsxDrawQuadUv(float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1,
                      uint32_t argb, uint32_t rsxTexOffset,
                      uint16_t texW, uint16_t texH, uint32_t texPitch);
uint32_t ps3RsxUploadRgbaTexture(const uint8_t* rgba, uint16_t w, uint16_t h, uint32_t* outPitch);

void ps3FontInit(void);
void ps3FontDrawText(float x, float y, float scale, uint32_t argb, const char* text);
void ps3FontDrawTextShadow(float x, float y, float scale, uint32_t argb, const char* text);
float ps3FontMeasureText(float scale, const char* text);

int ps3EnsureGameData(void);
int ps3UiRunMissingDataScreen(const char* reasonMsg);
void ps3UiOpenQuickMenu(void);
int ps3UiIsQuickMenuOpen(void);
int ps3UiIsBenMenuOpen(void);
void ps3UiUpdateAndRenderQuickMenu(void);
void ps3UiToggleBenMenu(void);
void ps3TriggerImmediateSave(void);

#ifdef __cplusplus
}
#endif

#endif
