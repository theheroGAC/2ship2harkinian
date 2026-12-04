#include "gfx_rsx.h"
#include "ps3_hw.h"

#include <unistd.h>
#include <sys/systime.h>

static uint64_t g_bootTimeUs = 0;
static uint64_t g_lastFrameUs = 0;

static uint64_t getTimeUs(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000000ULL + ((uint64_t)nsec / 1000ULL);
}

namespace Fast {

void GfxWindowBackendPS3::Init(const char* gameName, const char* apiName, bool startFullScreen, uint32_t width,
                               uint32_t height, int32_t posX, int32_t posY) {
    (void)gameName;
    (void)apiName;
    (void)startFullScreen;
    (void)width;
    (void)height;
    (void)posX;
    (void)posY;
    ps3HwLog("boot: window init begin");
    ps3HwInit();
    ps3RsxInitContext();
    ps3HwLog("boot: window init done");
    g_bootTimeUs = getTimeUs();
    g_lastFrameUs = g_bootTimeUs;
    mFullScreen = true;
    mIsRunning = true;
    mTargetFps = 60;
}

void GfxWindowBackendPS3::Close() {
    mIsRunning = false;
    ps3HwRequestQuit();
}

void GfxWindowBackendPS3::SetKeyboardCallbacks(bool (*onKeyDown)(int scancode), bool (*onKeyUp)(int scancode),
                                               void (*onAllKeysUp)()) {
    mOnKeyDown = onKeyDown;
    mOnKeyUp = onKeyUp;
    (void)onAllKeysUp;
}

void GfxWindowBackendPS3::SetMouseCallbacks(bool (*onMouseButtonDown)(int btn), bool (*onMouseButtonUp)(int btn)) {
    mOnMouseButtonDown = onMouseButtonDown;
    mOnMouseButtonUp = onMouseButtonUp;
}

void GfxWindowBackendPS3::SetFullscreenChangedCallback(void (*onFullscreenChanged)(bool is_now_fullscreen)) {
    mOnFullscreenChanged = onFullscreenChanged;
}

void GfxWindowBackendPS3::SetFullscreen(bool fullscreen) {
    (void)fullscreen;
    mFullScreen = true;
}

void GfxWindowBackendPS3::GetActiveWindowRefreshRate(uint32_t* refreshRate) {
    if (refreshRate) {
        *refreshRate = 60;
    }
}

void GfxWindowBackendPS3::SetCursorVisibility(bool visability) {
    (void)visability;
}

void GfxWindowBackendPS3::SetMousePos(int32_t posX, int32_t posY) {
    (void)posX;
    (void)posY;
}

void GfxWindowBackendPS3::GetMousePos(int32_t* x, int32_t* y) {
    if (x) *x = (int32_t)(ps3RsxGetWidth() / 2);
    if (y) *y = (int32_t)(ps3RsxGetHeight() / 2);
}

void GfxWindowBackendPS3::GetMouseDelta(int32_t* x, int32_t* y) {
    if (x) *x = 0;
    if (y) *y = 0;
}

void GfxWindowBackendPS3::GetMouseWheel(float* x, float* y) {
    if (x) *x = 0.0f;
    if (y) *y = 0.0f;
}

bool GfxWindowBackendPS3::GetMouseState(uint32_t btn) {
    (void)btn;
    return false;
}

void GfxWindowBackendPS3::SetMouseCapture(bool capture) {
    (void)capture;
}

bool GfxWindowBackendPS3::IsMouseCaptured() {
    return false;
}

void GfxWindowBackendPS3::GetDimensions(uint32_t* width, uint32_t* height, int32_t* posX, int32_t* posY) {
    if (width) *width = ps3RsxGetWidth();
    if (height) *height = ps3RsxGetHeight();
    if (posX) *posX = 0;
    if (posY) *posY = 0;
}

void GfxWindowBackendPS3::SetDimensions(uint32_t width, uint32_t height, int32_t posX, int32_t posY) {
    (void)width;
    (void)height;
    (void)posX;
    (void)posY;
}

Ship::WindowRect GfxWindowBackendPS3::GetPrimaryMonitorRect() {
    return { 0, 0, (int)ps3RsxGetWidth(), (int)ps3RsxGetHeight() };
}

void GfxWindowBackendPS3::HandleEvents() {
    ps3HwPoll();
    if (ps3HwShouldQuit()) {
        mIsRunning = false;
        return;
    }
    if (!ps3UiIsQuickMenuOpen()) {
        Ps3PadState pad;
        ps3InputGetState(0, &pad);
        uint32_t pressed = ps3InputConsumePressed(0) | pad.pressed;
        int benOpen = ps3UiIsBenMenuOpen();
        if (benOpen && (pressed & PS3_BTN_SELECT)) {
            ps3InputSuppressUntilReleased(0, pad.buttons);
            ps3UiToggleBenMenu();
            return;
        }
        bool l3r3Combo = ((pad.buttons & (PS3_BTN_L3 | PS3_BTN_R3)) == (PS3_BTN_L3 | PS3_BTN_R3)) &&
                         ((pressed & (PS3_BTN_L3 | PS3_BTN_R3)) != 0);
        if (!benOpen && ((pressed & PS3_BTN_SELECT) || l3r3Combo)) {
            ps3UiOpenQuickMenu();
        }
    }
}

bool GfxWindowBackendPS3::IsFrameReady() {
    return true;
}

void GfxWindowBackendPS3::SwapBuffersBegin() {
    static int firstFrameLogged = 0;
    if (!firstFrameLogged) {
        firstFrameLogged = 1;
        ps3HwLog("boot: first frame");
    }
    if (ps3UiIsQuickMenuOpen()) {
        ps3UiUpdateAndRenderQuickMenu();
    }
    ps3RsxFlipNow();
}

void GfxWindowBackendPS3::SwapBuffersEnd() {
    uint32_t fps = mTargetFps > 0 ? mTargetFps : 60;
    if (ps3ConfigGet()->vsyncEnabled && fps >= 60) {
        g_lastFrameUs = getTimeUs();
        return;
    }
    uint64_t targetFrameUs = 1000000ULL / (uint64_t)fps;
    uint64_t now = getTimeUs();
    if (now - g_lastFrameUs < targetFrameUs) {
        uint64_t sleepUs = targetFrameUs - (now - g_lastFrameUs);
        if (sleepUs > 400 && sleepUs < 100000) {
            usleep((useconds_t)(sleepUs - 200));
        }
    }
    g_lastFrameUs = getTimeUs();
}

double GfxWindowBackendPS3::GetTime() {
    uint64_t now = getTimeUs();
    if (g_bootTimeUs == 0) {
        g_bootTimeUs = now;
    }
    return (double)(now - g_bootTimeUs) / 1000000.0;
}

int GfxWindowBackendPS3::GetTargetFps() {
    return (int)mTargetFps;
}

void GfxWindowBackendPS3::SetTargetFps(int fps) {
    if (fps < 15) fps = 15;
    if (fps > 240) fps = 240;
    mTargetFps = (uint32_t)fps;
}

void GfxWindowBackendPS3::SetMaxFrameLatency(int latency) {
    (void)latency;
}

const char* GfxWindowBackendPS3::GetKeyName(int scancode) {
    (void)scancode;
    return "";
}

bool GfxWindowBackendPS3::CanDisableVsync() {
    return true;
}

bool GfxWindowBackendPS3::IsRunning() {
    return mIsRunning && !ps3HwShouldQuit();
}

void GfxWindowBackendPS3::Destroy() {
}

bool GfxWindowBackendPS3::IsFullscreen() {
    return true;
}

}
