#include "ps3_hw.h"
#include "gfx_rsx.h"
#include "ps3_diag.h"

#include <exception>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/systime.h>
#include <sysmodule/sysmodule.h>

#include "ship/Context.h"
#include "ship/config/Config.h"
#include "ship/config/ConsoleVariable.h"
#include "ship/window/Window.h"
#include "ship/window/gui/Gui.h"

extern "C" void SaveManager_FlushToDiskPS3(void);

typedef struct FoundCandidate {
    char path[512];
    uint64_t sizeBytes;
    uint32_t crc1;
    int isO2r;
    int isCustomO2r;
    int isRom;
    int validCrc;
} FoundCandidate;

static FoundCandidate g_foundMmo2r;
static FoundCandidate g_found2shipO2r;
static FoundCandidate g_foundRom;
static char g_statusMessage[256] = "Ready. Press [X] to scan USB/HDD or [SQUARE] to import.";
static int g_quickMenuOpen = 0;
static int g_quickMenuCursor = 0;
static const int kQuickMenuNumItems = 8;
static int g_saveFeedbackTimer = 0;
static uint32_t g_qmPrevButtons = 0;
static uint32_t g_qmIgnoreUntilRelease = 0;
static uint32_t g_qmHoldBtn = 0;
static uint64_t g_qmHoldStartUs = 0;
static uint64_t g_qmHoldLastRepeatUs = 0;

static uint64_t ps3UiGetTimeUs(void) {
    u64 sec = 0, nsec = 0;
    sysGetCurrentTime(&sec, &nsec);
    return (uint64_t)sec * 1000000ULL + ((uint64_t)nsec / 1000ULL);
}

static void drawFittedTextShadow(float x, float y, float maxWidth, float scale, uint32_t argb, const char* text) {
    if (!text || maxWidth <= 0.0f) {
        return;
    }
    float measured = ps3FontMeasureText(scale, text);
    if (measured > maxWidth && measured > 0.0f) {
        scale *= (maxWidth / measured);
        if (scale < 0.75f) {
            scale = 0.75f;
        }
    }
    ps3FontDrawTextShadow(x, y, scale, argb, text);
}

static int fileExistsSize(const char* path, uint64_t* outSize) {
    struct stat st;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
        if (outSize) *outSize = (uint64_t)st.st_size;
        return 1;
    }
    return 0;
}

static uint32_t readRomCrc1(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    uint8_t hdr[64];
    size_t n = fread(hdr, 1, sizeof(hdr), f);
    fclose(f);
    if (n < 24) return 0;

    uint32_t magic = ((uint32_t)hdr[0] << 24) | ((uint32_t)hdr[1] << 16) | ((uint32_t)hdr[2] << 8) | hdr[3];
    if (magic == 0x37804012u) {
        for (size_t i = 0; i < 64; i += 2) {
            uint8_t t = hdr[i];
            hdr[i] = hdr[i + 1];
            hdr[i + 1] = t;
        }
    } else if (magic == 0x40123780u) {
        for (size_t i = 0; i < 64; i += 4) {
            uint8_t t0 = hdr[i], t1 = hdr[i + 1];
            hdr[i] = hdr[i + 3];
            hdr[i + 1] = hdr[i + 2];
            hdr[i + 2] = t1;
            hdr[i + 3] = t0;
        }
    }
    return ((uint32_t)hdr[16] << 24) | ((uint32_t)hdr[17] << 16) | ((uint32_t)hdr[18] << 8) | hdr[19];
}

static void checkFileCandidate(const char* fullPath, const char* fileName) {
    uint64_t sz = 0;
    if (!fileExistsSize(fullPath, &sz)) {
        return;
    }
    if (strcasecmp(fileName, "mm.o2r") == 0 || strcasecmp(fileName, "mm.otr") == 0) {
        if (!g_foundMmo2r.isO2r && sz > 1024 * 1024) {
            snprintf(g_foundMmo2r.path, sizeof(g_foundMmo2r.path), "%s", fullPath);
            g_foundMmo2r.sizeBytes = sz;
            g_foundMmo2r.isO2r = 1;
        }
        return;
    }
    if (strcasecmp(fileName, "2ship.o2r") == 0 || strcasecmp(fileName, "2ship.otr") == 0) {
        if (!g_found2shipO2r.isCustomO2r && sz > 64 * 1024) {
            snprintf(g_found2shipO2r.path, sizeof(g_found2shipO2r.path), "%s", fullPath);
            g_found2shipO2r.sizeBytes = sz;
            g_found2shipO2r.isCustomO2r = 1;
        }
        return;
    }
    size_t len = strlen(fileName);
    if (len > 4 && (strcasecmp(fileName + len - 4, ".z64") == 0 ||
                    strcasecmp(fileName + len - 4, ".n64") == 0 ||
                    strcasecmp(fileName + len - 4, ".v64") == 0)) {
        if (sz >= 16 * 1024 * 1024 && sz <= 64 * 1024 * 1024) {
            uint32_t crc1 = readRomCrc1(fullPath);
            int valid = (crc1 == 0x5354631Cu || crc1 == 0xB443EB08u) ? 1 : 0;
            if (!g_foundRom.isRom || (valid && !g_foundRom.validCrc)) {
                snprintf(g_foundRom.path, sizeof(g_foundRom.path), "%s", fullPath);
                g_foundRom.sizeBytes = sz;
                g_foundRom.crc1 = crc1;
                g_foundRom.isRom = 1;
                g_foundRom.validCrc = valid;
            }
        }
    }
}

static void scanDirectoryForAssets(const char* dirPath) {
    DIR* d = opendir(dirPath);
    if (!d) return;
    struct dirent* ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char full[512];
        snprintf(full, sizeof(full), "%s/%s", dirPath, ent->d_name);
        checkFileCandidate(full, ent->d_name);
    }
    closedir(d);
}

static void scanAllStorageLocations(void) {
    memset(&g_foundMmo2r, 0, sizeof(g_foundMmo2r));
    memset(&g_found2shipO2r, 0, sizeof(g_found2shipO2r));
    memset(&g_foundRom, 0, sizeof(g_foundRom));

    checkFileCandidate(PS3_ROOT_DIR "/2ship.o2r", "2ship.o2r");
    checkFileCandidate(PS3_USRDIR_PATH "/2ship.o2r", "2ship.o2r");
    checkFileCandidate(PS3_ROOT_DIR "/mm.o2r", "mm.o2r");
    checkFileCandidate(PS3_USRDIR_PATH "/mm.o2r", "mm.o2r");

    for (int u = 0; u < 8; ++u) {
        char usbDir[128];
        snprintf(usbDir, sizeof(usbDir), "/dev_usb00%d", u);
        scanDirectoryForAssets(usbDir);
        snprintf(usbDir, sizeof(usbDir), "/dev_usb00%d/2ship2harkinian", u);
        scanDirectoryForAssets(usbDir);
        snprintf(usbDir, sizeof(usbDir), "/dev_usb00%d/roms", u);
        scanDirectoryForAssets(usbDir);
        snprintf(usbDir, sizeof(usbDir), "/dev_usb00%d/ROMS", u);
        scanDirectoryForAssets(usbDir);
    }

    scanDirectoryForAssets(PS3_ROOT_DIR);
    scanDirectoryForAssets(PS3_USRDIR_PATH);
    scanDirectoryForAssets("/dev_hdd0/ROMS");
    scanDirectoryForAssets("/dev_hdd0/roms");
    scanDirectoryForAssets("/dev_hdd0/packages");

    if (g_foundMmo2r.isO2r) {
        ps3HwLog("scan: mm.o2r %s", g_foundMmo2r.path);
    }
    if (g_found2shipO2r.isCustomO2r) {
        ps3HwLog("scan: 2ship.o2r %s", g_found2shipO2r.path);
    }
    if (g_foundRom.isRom) {
        ps3HwLog("scan: rom %s crc 0x%08X valid %d", g_foundRom.path, (unsigned)g_foundRom.crc1,
                 g_foundRom.validCrc);
    }

    if (g_foundMmo2r.isO2r) {
        snprintf(g_statusMessage, sizeof(g_statusMessage),
                 "FOUND mm.o2r (%llu MB) at %s!",
                 (unsigned long long)(g_foundMmo2r.sizeBytes / (1024 * 1024)), g_foundMmo2r.path);
    } else if (g_foundRom.isRom && g_foundRom.validCrc) {
        snprintf(g_statusMessage, sizeof(g_statusMessage),
                 "Majora's Mask USA ROM found (CRC 0x%08X). Generated mm.o2r required on USB/HDD.",
                 g_foundRom.crc1);
    } else {
        snprintf(g_statusMessage, sizeof(g_statusMessage),
                 "mm.o2r not found. Insert a USB drive with mm.o2r and press [X] or [SQUARE].");
    }
}

static void renderProgressScreen(const char* title, const char* fileMsg, uint64_t doneBytes, uint64_t totalBytes) {
    float sw = (float)ps3RsxGetWidth();
    float sh = (float)ps3RsxGetHeight();
    float bx = sw * 0.12f;
    float by = sh * 0.25f;
    float bw = sw * 0.76f;
    float bh = sh * 0.46f;

    ps3RsxBeginUiFrame(0xFF10071C);
    ps3RsxDrawRect(bx - 4.0f, by - 4.0f, bw + 8.0f, bh + 8.0f, 0xFFE2B43B);
    ps3RsxDrawRect(bx, by, bw, bh, 0xFF1A0D2E);
    ps3RsxDrawRect(bx, by, bw, 54.0f, 0xFF321656);

    ps3FontDrawTextShadow(bx + 26.0f, by + 16.0f, 2.2f, 0xFFFFDF70, title);
    ps3FontDrawTextShadow(bx + 26.0f, by + 84.0f, 1.7f, 0xFFFFFFFF, fileMsg);

    float pct = (totalBytes > 0) ? ((float)doneBytes / (float)totalBytes) : 0.0f;
    if (pct < 0.0f) pct = 0.0f;
    if (pct > 1.0f) pct = 1.0f;

    float pbx = bx + 36.0f;
    float pby = by + 145.0f;
    float pbw = bw - 72.0f;
    float pbh = 36.0f;
    ps3RsxDrawRect(pbx - 2.0f, pby - 2.0f, pbw + 4.0f, pbh + 4.0f, 0xFFE2B43B);
    ps3RsxDrawRect(pbx, pby, pbw, pbh, 0xFF0C0516);
    ps3RsxDrawRect(pbx, pby, pbw * pct, pbh, 0xFF56D87E);

    char progText[128];
    snprintf(progText, sizeof(progText), "%d%%  (%llu / %llu KB)",
             (int)(pct * 100.0f),
             (unsigned long long)(doneBytes / 1024),
             (unsigned long long)(totalBytes / 1024));
    ps3FontDrawTextShadow(pbx + 16.0f, pby + 9.0f, 1.8f, 0xFFFFFFFF, progText);
    ps3FontDrawTextShadow(bx + 26.0f, by + bh - 42.0f, 1.5f, 0xFFD0B8F0,
                          "PORT BY theheroGAC - Do not turn off the PS3 system...");
    ps3RsxEndUiFrame();
}

static int copyFileWithProgress(const char* srcPath, const char* dstPath, const char* label) {
    if (strcmp(srcPath, dstPath) == 0) {
        return 1;
    }
    uint64_t totalSize = 0;
    if (!fileExistsSize(srcPath, &totalSize)) {
        ps3BootTraceFmt("copy: src missing %s", srcPath);
        return 0;
    }
    FILE* in = fopen(srcPath, "rb");
    if (!in) {
        ps3BootTraceFmt("copy: fopen src failed %s", srcPath);
        return 0;
    }
    FILE* out = fopen(dstPath, "wb");
    if (!out) {
        ps3BootTraceFmt("copy: fopen dst failed %s", dstPath);
        fclose(in);
        return 0;
    }

    size_t chunkSz = 256 * 1024;
    uint8_t* buf = (uint8_t*)malloc(chunkSz);
    if (!buf) {
        ps3BootTrace("copy: malloc failed");
        fclose(out);
        fclose(in);
        return 0;
    }

    ps3BootTraceFmt("copy: start %s -> %s (%llu)", srcPath, dstPath, (unsigned long long)totalSize);
    uint64_t copied = 0;
    size_t n = 0;
    uint32_t step = 0;
    int firstFrameLogged = 0;
    int chunk1Logged = 0;
    int frame2Logged = 0;
    while ((n = fread(buf, 1, chunkSz, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ps3BootTraceFmt("copy: fwrite failed at %llu", (unsigned long long)copied);
            free(buf);
            fclose(out);
            fclose(in);
            return 0;
        }
        copied += (uint64_t)n;
        if (!chunk1Logged && step == 1) {
            ps3BootTraceFmt("copy: chunk1 copied=%llu", (unsigned long long)copied);
            chunk1Logged = 1;
        }
        if ((step & 3u) == 0 || copied == totalSize) {
            int curStep = (int)step;
            if (!frame2Logged && curStep == 4) {
                ps3BootTraceFmt("copy: before frame2 copied=%llu", (unsigned long long)copied);
            } else if ((curStep & 15u) == 0 && curStep > 0) {
                ps3BootTraceFmt("copy: prog step=%d copied=%llu/%llu",
                                curStep, (unsigned long long)copied, (unsigned long long)totalSize);
            }
            ps3HwPoll();
            if (!firstFrameLogged) {
                ps3BootTrace("copy: before first renderProgressScreen");
            }
            renderProgressScreen("IMPORTING DATA TO PS3 HDD", label, copied, totalSize);
            if (!firstFrameLogged) {
                ps3BootTrace("copy: after first renderProgressScreen");
                firstFrameLogged = 1;
            }
            if (!frame2Logged && curStep == 4) {
                ps3BootTrace("copy: after frame2 renderProgressScreen");
                frame2Logged = 1;
            }
        }
        step++;
    }
    ps3BootTraceFmt("copy: loop end n=%zu ferr=%d copied=%llu", n, ferror(in), (unsigned long long)copied);
    free(buf);
    fflush(out);
    fsync(fileno(out));
    fclose(out);
    fclose(in);
    ps3BootTraceFmt("copy: done %llu bytes", (unsigned long long)copied);
    return 1;
}

extern "C" void ps3UiShowFatalAndWait(const char* title, const char* line1, const char* line2, const char* line3) {
    static int inFatal = 0;
    if (inFatal) {
        return;
    }
    inFatal = 1;

    unsigned long long totalKb = 0, availKb = 0, sbrkUsedKb = 0, sbrkTotalKb = 0;
    ps3BootQueryMem(&totalKb, &availKb, &sbrkUsedKb, &sbrkTotalKb);
    const char* lastStep = ps3BootTraceLast();

    ps3BootTraceFmt("FATAL: %s | %s | %s | %s | step=%s | mem avail=%lluKB sbrk=%llu/%lluKB",
        title ? title : "",
        line1 ? line1 : "",
        line2 ? line2 : "",
        line3 ? line3 : "",
        lastStep ? lastStep : "",
        availKb,
        sbrkUsedKb,
        sbrkTotalKb);

    sysModuleLoad(SYSMODULE_GCM_SYS);
    sysModuleLoad(SYSMODULE_IO);
    sysModuleLoad(SYSMODULE_SYSUTIL);
    ps3InputInit();
    ps3RsxInitContext();

    char memLine[192];
    char stepLine[256];
    snprintf(memLine, sizeof(memLine),
        "Free LV2 RAM: %llu KB / %llu KB  |  Heap sbrk: %llu / %llu KB",
        availKb, totalKb, sbrkUsedKb, sbrkTotalKb);
    snprintf(stepLine, sizeof(stepLine),
        "Last boot step: %.180s", lastStep ? lastStep : "unknown");

    int frames = 0;
    while (!ps3HwShouldQuit()) {
        ps3HwPoll();
        ps3InputPoll();
        Ps3PadState pad;
        ps3InputGetState(0, &pad);
        if (frames > 30 && (pad.pressed & (PS3_BTN_START | PS3_BTN_CROSS))) {
            break;
        }

        float sw = (float)ps3RsxGetWidth();
        float sh = (float)ps3RsxGetHeight();
        float pw = sw - 120.0f;
        float ph = sh - 120.0f;
        float px = 60.0f;
        float py = 60.0f;

        ps3RsxBeginUiFrame(0xFF1A050A);
        ps3RsxDrawRect(px - 3.0f, py - 3.0f, pw + 6.0f, ph + 6.0f, 0xFFE6B840);
        ps3RsxDrawRect(px, py, pw, ph, 0xFF280B14);
        ps3RsxDrawRect(px, py, pw, 68.0f, 0xFF4D101E);
        ps3RsxDrawRect(px, py + 66.0f, pw, 3.0f, 0xFFE6B840);

        ps3FontDrawTextShadow(px + 24.0f, py + 18.0f, 2.3f, 0xFFFFDF6D,
            (title && title[0]) ? title : "2SHIP2HARKINIAN PS3 - BOOT ERROR");

        float cy = py + 94.0f;
        if (line1 && line1[0]) {
            ps3FontDrawTextShadow(px + 26.0f, cy, 1.85f, 0xFFFFFFFF, line1);
            cy += 44.0f;
        }
        if (line2 && line2[0]) {
            ps3FontDrawTextShadow(px + 26.0f, cy, 1.65f, 0xFFFFB8B8, line2);
            cy += 40.0f;
        }
        if (line3 && line3[0]) {
            ps3FontDrawTextShadow(px + 26.0f, cy, 1.55f, 0xFFE0D0FF, line3);
            cy += 40.0f;
        }
        cy += 16.0f;
        ps3FontDrawTextShadow(px + 26.0f, cy, 1.55f, 0xFF9DF0FF, stepLine);
        cy += 38.0f;
        ps3FontDrawTextShadow(px + 26.0f, cy, 1.55f, 0xFFA6FFAF, memLine);
        cy += 38.0f;
        ps3FontDrawTextShadow(px + 26.0f, cy, 1.45f, 0xFFD8D0E8,
            "Detailed log saved to /dev_hdd0/2ship2harkinian/boot_trace.txt");

        float fy = py + ph - 52.0f;
        ps3RsxDrawRect(px, fy, pw, 52.0f, 0xFF3A0D18);
        ps3RsxDrawRect(px, fy, pw, 2.0f, 0xFFE6B840);
        ps3FontDrawTextShadow(px + 24.0f, fy + 14.0f, 1.75f, 0xFFFFDF6D,
            "Press [X] or [START] to return to XMB");

        ps3RsxEndUiFrame();
        frames++;
        usleep(16000);
    }
    inFatal = 0;
}

static void ps3TerminateHandler(void) {
    static int inTerminate = 0;
    if (inTerminate) {
        _exit(1);
    }
    inTerminate = 1;

    char whatBuf[240];
    snprintf(whatBuf, sizeof(whatBuf), "%s", "std::terminate called without an active exception");
    std::exception_ptr eptr = std::current_exception();
    if (eptr) {
        try {
            std::rethrow_exception(eptr);
        } catch (const std::exception& e) {
            snprintf(whatBuf, sizeof(whatBuf), "%.230s", (e.what() && e.what()[0]) ? e.what() : "std::exception");
        } catch (...) {
            snprintf(whatBuf, sizeof(whatBuf), "%s", "Unknown C++ exception");
        }
    }
    ps3UiShowFatalAndWait(
        "2SHIP2HARKINIAN PS3 - UNHANDLED C++ EXCEPTION",
        whatBuf,
        "Check boot_trace.txt in /dev_hdd0/2ship2harkinian/",
        "");
    _exit(1);
}

__attribute__((constructor(125))) static void ps3EarlyCppTerminateCtor(void) {
    std::set_terminate(ps3TerminateHandler);
    ps3BootTrace("ctor125: terminate handler installed");
}

extern "C" int ps3UiRunMissingDataScreen(const char* reasonMsg) {
    ps3HwInit();
    ps3RsxInitContext();
    scanAllStorageLocations();
    if (reasonMsg && reasonMsg[0] != '\0') {
        snprintf(g_statusMessage, sizeof(g_statusMessage), "%s", reasonMsg);
    }

    while (!ps3HwShouldQuit()) {
        ps3HwPoll();
        Ps3PadState pad;
        ps3InputGetState(0, &pad);

        uint64_t hddMmSize = 0;
        uint64_t hdd2shipSize = 0;
        int hasHddMm = fileExistsSize(PS3_ROOT_DIR "/mm.o2r", &hddMmSize);
        int hasHdd2ship = fileExistsSize(PS3_ROOT_DIR "/2ship.o2r", &hdd2shipSize);

        if (hasHddMm && hasHdd2ship) {
            return 0;
        }

        if (pad.pressed & PS3_BTN_START) {
            ps3HwRequestQuit();
            return -1;
        }

        if (pad.pressed & PS3_BTN_CROSS) {
            scanAllStorageLocations();
        }

        if (pad.pressed & PS3_BTN_SQUARE) {
            scanAllStorageLocations();
            int importedAny = 0;
            if (!hasHdd2ship && g_found2shipO2r.isCustomO2r) {
                if (copyFileWithProgress(g_found2shipO2r.path, PS3_ROOT_DIR "/2ship.o2r",
                                         "Copying 2ship.o2r to /dev_hdd0/2ship2harkinian/2ship.o2r...")) {
                    importedAny = 1;
                }
            }
            if (!hasHddMm && g_foundMmo2r.isO2r) {
                if (copyFileWithProgress(g_foundMmo2r.path, PS3_ROOT_DIR "/mm.o2r",
                                         "Copying mm.o2r to /dev_hdd0/2ship2harkinian/mm.o2r...")) {
                    importedAny = 1;
                }
            } else if (!hasHddMm && g_foundRom.isRom) {
                if (copyFileWithProgress(g_foundRom.path, PS3_ROOT_DIR "/mm.z64",
                                         "Copying Majora's Mask ROM to /dev_hdd0/2ship2harkinian/mm.z64...")) {
                    snprintf(g_statusMessage, sizeof(g_statusMessage),
                             "ROM copied! Generate mm.o2r on PC or copy mm.o2r to USB and press [SQUARE].");
                }
            }
            if (fileExistsSize(PS3_ROOT_DIR "/mm.o2r", &hddMmSize) &&
                fileExistsSize(PS3_ROOT_DIR "/2ship.o2r", &hdd2shipSize)) {
                return 0;
            }
            if (!importedAny && !g_foundMmo2r.isO2r) {
                snprintf(g_statusMessage, sizeof(g_statusMessage),
                         "No mm.o2r file found on USB (/dev_usb000..007) or HDD.");
            }
        }

        float sw = (float)ps3RsxGetWidth();
        float sh = (float)ps3RsxGetHeight();
        float px = sw * 0.06f;
        float py = sh * 0.06f;
        float pw = sw * 0.88f;
        float ph = sh * 0.88f;

        ps3RsxBeginUiFrame(0xFF0E061A);

        ps3RsxDrawRect(px - 3.0f, py - 3.0f, pw + 6.0f, ph + 6.0f, 0xFFE6B840);
        ps3RsxDrawRect(px, py, pw, ph, 0xFF170B2A);
        ps3RsxDrawRect(px, py, pw, 72.0f, 0xFF2F1454);
        ps3RsxDrawRect(px, py + 70.0f, pw, 3.0f, 0xFFE6B840);

        ps3FontDrawTextShadow(px + 24.0f, py + 14.0f, 2.5f, 0xFFFFDF6D,
                              "2SHIP2HARKINIAN - PLAYSTATION 3 EDITION");
        ps3FontDrawTextShadow(px + 24.0f, py + 44.0f, 1.6f, 0xFFD9C0FF,
                              "PORT BY theheroGAC  |  THE LEGEND OF ZELDA: MAJORA'S MASK (v5.1.0)");

        float cy = py + 92.0f;
        ps3FontDrawTextShadow(px + 26.0f, cy, 2.0f, 0xFFFF6B6B,
                              "WARNING: MISSING GAME DATA (mm.o2r)");
        cy += 34.0f;

        ps3RsxDrawRect(px + 22.0f, cy, pw - 44.0f, 134.0f, 0xFF21103A);
        ps3RsxDrawRect(px + 22.0f, cy, 5.0f, 134.0f, 0xFFE6B840);

        char lineBuf[256];
        snprintf(lineBuf, sizeof(lineBuf), "1) Engine Archive (2ship.o2r) : %s (%llu KB)",
                 hasHdd2ship ? "[OK - INSTALLED]" : (g_found2shipO2r.isCustomO2r ? "[FOUND ON USB/USRDIR]" : "[MISSING]"),
                 (unsigned long long)(hasHdd2ship ? (hdd2shipSize / 1024) : (g_found2shipO2r.sizeBytes / 1024)));
        ps3FontDrawTextShadow(px + 40.0f, cy + 14.0f, 1.6f,
                              hasHdd2ship ? 0xFF5CE686 : 0xFFFFC857, lineBuf);

        snprintf(lineBuf, sizeof(lineBuf), "2) Game Archive (mm.o2r)      : %s",
                 hasHddMm ? "[OK - INSTALLED]" : (g_foundMmo2r.isO2r ? "[READY TO IMPORT FROM USB]" : "[MISSING]"));
        ps3FontDrawTextShadow(px + 40.0f, cy + 44.0f, 1.6f,
                              hasHddMm ? 0xFF5CE686 : (g_foundMmo2r.isO2r ? 0xFF5CE6FF : 0xFFFF6B6B), lineBuf);

        snprintf(lineBuf, sizeof(lineBuf), "3) N64 ROM Detected           : %s",
                 g_foundRom.isRom ? g_foundRom.path : "No .z64/.n64/.v64 ROM detected");
        ps3FontDrawTextShadow(px + 40.0f, cy + 74.0f, 1.5f,
                              g_foundRom.validCrc ? 0xFF5CE686 : 0xFFC5B4E3, lineBuf);

        ps3FontDrawTextShadow(px + 40.0f, cy + 102.0f, 1.5f, 0xFF9BE8B8,
                              "4) HDD Save Folder            : /dev_hdd0/2ship2harkinian/saves/ [READY]");

        cy += 152.0f;
        ps3FontDrawTextShadow(px + 26.0f, cy, 1.8f, 0xFFFFDF6D,
                              "DATA INSTALLATION INSTRUCTIONS:");
        cy += 28.0f;
        ps3FontDrawTextShadow(px + 34.0f, cy, 1.55f, 0xFFEDE4FF,
                              "- Copy 'mm.o2r' (generated from Majora's Mask NTSC-U 1.0 CRC 0x5354631C)");
        cy += 23.0f;
        ps3FontDrawTextShadow(px + 34.0f, cy, 1.55f, 0xFFEDE4FF,
                              "  to /dev_hdd0/2ship2harkinian/mm.o2r via FTP / IrisMAN / multiMAN,");
        cy += 23.0f;
        ps3FontDrawTextShadow(px + 34.0f, cy, 1.55f, 0xFFEDE4FF,
                              "- OR insert a FAT32 USB drive with 'mm.o2r' in the root directory");
        cy += 23.0f;
        ps3FontDrawTextShadow(px + 34.0f, cy, 1.55f, 0xFFEDE4FF,
                              "  (/dev_usb000/mm.o2r) and press [SQUARE] to copy it automatically to HDD!");

        cy += 38.0f;
        ps3RsxDrawRect(px + 22.0f, cy, pw - 44.0f, 44.0f, 0xFF100620);
        ps3RsxDrawRect(px + 22.0f, cy, pw - 44.0f, 2.0f, 0xFF7B4EC2);
        ps3FontDrawTextShadow(px + 34.0f, cy + 13.0f, 1.55f, 0xFF6AE2FF, g_statusMessage);

        float fy = py + ph - 56.0f;
        ps3RsxDrawRect(px, fy, pw, 56.0f, 0xFF240F40);
        ps3RsxDrawRect(px, fy, pw, 2.0f, 0xFFE6B840);
        drawFittedTextShadow(px + 28.0f, fy + 18.0f, pw - 56.0f, 1.75f, 0xFFFFE588,
                             "[X] Rescan USB/HDD    [SQUARE] Import from USB to HDD    [START] Exit to XMB");

        ps3RsxEndUiFrame();
    }
    return -1;
}

extern "C" int ps3EnsureGameData(void) {
    ps3HwInit();
    ps3HwLog("boot: ps3EnsureGameData");
    uint64_t hddSz = 0;
    uint64_t usrSz = 0;
    int hasHdd = fileExistsSize(PS3_ROOT_DIR "/mm.o2r", &hddSz);
    int hasUsr = fileExistsSize(PS3_USRDIR_PATH "/mm.o2r", &usrSz);
    if (hasHdd || hasUsr) {
        ps3HwLog("boot: mm.o2r hdd=%llu usr=%llu",
                 (unsigned long long)hddSz, (unsigned long long)usrSz);
        if (hasUsr && (!hasHdd || hddSz != usrSz)) {
            ps3BootTrace("ps3EnsureGameData: init rsx before mm.o2r copy");
            ps3RsxInitContext();
            int copied = copyFileWithProgress(PS3_USRDIR_PATH "/mm.o2r", PS3_ROOT_DIR "/mm.o2r",
                                              "Initial setup of mm.o2r to /dev_hdd0/2ship2harkinian/mm.o2r...");
            ps3BootTraceFmt("ps3EnsureGameData: copy result=%d", copied);
            if (!copied) {
                unlink(PS3_ROOT_DIR "/mm.o2r");
                return ps3UiRunMissingDataScreen(NULL);
            }
        }
        ps3BootTrace("ps3EnsureGameData: return 0");
        return 0;
    }
    return ps3UiRunMissingDataScreen(NULL);
}

extern "C" void ps3ConfigApplyToEngine(void) {
    const Ps3UserConfig* cfg = ps3ConfigGet();
    auto ctx = Ship::Context::GetRawInstance();
    if (!ctx) {
        return;
    }
    auto cvars = ctx->GetConsoleVariables();
    if (cvars) {
        cvars->SetInteger("gInterpolationFPS", cfg->targetFps);
        cvars->SetInteger("gMatchRefreshRate", 0);
        cvars->SetInteger(CVAR_TEXTURE_FILTER, cfg->texFilter);
        cvars->SetInteger(CVAR_VSYNC_ENABLED, cfg->vsyncEnabled);
        cvars->SetInteger("gWindows.Menu", 0);
        cvars->SetInteger(CVAR_IMGUI_CONTROLLER_NAV, 1);
    }
}

extern "C" int ps3UiIsBenMenuOpen(void) {
    auto ctx = Ship::Context::GetRawInstance();
    if (!ctx || !ctx->GetWindow() || !ctx->GetWindow()->GetGui()) {
        return 0;
    }
    return ctx->GetWindow()->GetGui()->GetMenuOrMenubarVisible() ? 1 : 0;
}

extern "C" void ps3UiToggleBenMenu(void) {
    auto ctx = Ship::Context::GetRawInstance();
    if (!ctx || !ctx->GetWindow() || !ctx->GetWindow()->GetGui()) {
        return;
    }
    auto cvars = ctx->GetConsoleVariables();
    if (cvars) {
        cvars->SetInteger(CVAR_IMGUI_CONTROLLER_NAV, 1);
    }
    auto gui = ctx->GetWindow()->GetGui();
    if (gui->GetMenu()) {
        gui->GetMenu()->ToggleVisibility();
    } else if (gui->GetMenuBar()) {
        gui->GetMenuBar()->ToggleVisibility();
    }
}

extern "C" void ps3RsxDumpSpikeLog(void);

extern "C" void ps3TriggerImmediateSave(void) {
    ps3ConfigSave();
    SaveManager_FlushToDiskPS3();
    auto ctx = Ship::Context::GetRawInstance();
    if (ctx && ctx->GetConfig()) {
        ctx->GetConfig()->Save();
    }
    ps3RsxDumpSpikeLog();
    ps3InputSetRumble(0, 1, 180);
    g_saveFeedbackTimer = 120;
}

extern "C" void ps3UiOpenQuickMenu(void) {
    Ps3PadState pad;
    ps3InputGetState(0, &pad);
    ps3InputConsumePressed(0);
    g_quickMenuOpen = 1;
    if (g_quickMenuCursor < 0 || g_quickMenuCursor >= kQuickMenuNumItems) {
        g_quickMenuCursor = 0;
    }
    g_qmPrevButtons = pad.buttons | PS3_BTN_SELECT;
    g_qmIgnoreUntilRelease = pad.buttons | PS3_BTN_SELECT | PS3_BTN_L3 | PS3_BTN_R3;
    g_qmHoldBtn = 0;
    g_qmHoldStartUs = 0;
    g_qmHoldLastRepeatUs = 0;
}

extern "C" int ps3UiIsQuickMenuOpen(void) {
    return g_quickMenuOpen;
}

extern "C" void ps3UiUpdateAndRenderQuickMenu(void) {
    if (!g_quickMenuOpen) {
        return;
    }

    ps3InputPoll();
    uint32_t latched = ps3InputConsumePressed(0);
    Ps3PadState pad;
    ps3InputGetState(0, &pad);
    const Ps3UserConfig* cfg = ps3ConfigGet();

    uint32_t cur = pad.buttons;
    g_qmIgnoreUntilRelease &= cur;
    uint32_t trig = ((cur & ~g_qmPrevButtons) | latched) & ~g_qmIgnoreUntilRelease;
    g_qmPrevButtons = cur;

    uint32_t navDirMask = PS3_BTN_UP | PS3_BTN_DOWN;
    if (g_quickMenuCursor == 1 || g_quickMenuCursor == 2) {
        navDirMask |= PS3_BTN_LEFT | PS3_BTN_RIGHT;
    }
    uint32_t repCand = cur & ~g_qmIgnoreUntilRelease & navDirMask;
    if (repCand != 0u && (repCand & (repCand - 1u)) == 0u) {
        uint64_t nowUs = ps3UiGetTimeUs();
        if (repCand != g_qmHoldBtn) {
            g_qmHoldBtn = repCand;
            g_qmHoldStartUs = nowUs;
            g_qmHoldLastRepeatUs = nowUs;
        } else if ((nowUs - g_qmHoldStartUs) >= 380000ULL && (nowUs - g_qmHoldLastRepeatUs) >= 110000ULL) {
            trig |= repCand;
            g_qmHoldLastRepeatUs = nowUs;
        }
    } else {
        g_qmHoldBtn = 0;
    }

    const int numItems = kQuickMenuNumItems;
    if (trig & (PS3_BTN_CIRCLE | PS3_BTN_SELECT)) {
        ps3ConfigSave();
        g_quickMenuOpen = 0;
        g_qmHoldBtn = 0;
        ps3InputSuppressUntilReleased(0, cur | PS3_BTN_CIRCLE | PS3_BTN_SELECT);
        return;
    }
    if (trig & PS3_BTN_START) {
        ps3TriggerImmediateSave();
        ps3HwRequestQuit();
        g_quickMenuOpen = 0;
        g_qmHoldBtn = 0;
        return;
    }

    int moveUp = (trig & PS3_BTN_UP) != 0;
    int moveDown = (trig & PS3_BTN_DOWN) != 0;
    if (moveUp != moveDown) {
        g_quickMenuCursor = moveUp ? ((g_quickMenuCursor + numItems - 1) % numItems)
                                   : ((g_quickMenuCursor + 1) % numItems);
    }

    int dir = 0;
    int moveLeft = (trig & PS3_BTN_LEFT) != 0;
    int moveRight = (trig & PS3_BTN_RIGHT) != 0;
    if (moveLeft != moveRight) {
        dir = moveLeft ? -1 : 1;
    }

    if (dir != 0) {
        switch (g_quickMenuCursor) {
            case 1:
                ps3ConfigSetVolume(cfg->masterVolume + dir * 5);
                break;
            case 2:
                ps3ConfigSetOverscan(cfg->overscanPercent + dir);
                break;
            case 3:
                ps3ConfigSetTexFilter((cfg->texFilter + 3 + dir) % 3);
                ps3ConfigApplyToEngine();
                break;
            case 4: {
                int fps = cfg->targetFps;
                if (dir > 0) {
                    fps = (fps == 20) ? 30 : ((fps == 30) ? 60 : 20);
                } else {
                    fps = (fps == 60) ? 30 : ((fps == 30) ? 20 : 60);
                }
                ps3ConfigSetTargetFps(fps);
                break;
            }
            case 5:
                ps3ConfigSetVsync(!cfg->vsyncEnabled);
                ps3ConfigApplyToEngine();
                break;
            case 6:
                ps3ConfigSetSwapSticks(!cfg->swapSticks);
                break;
            default:
                break;
        }
    }

    if (trig & PS3_BTN_CROSS) {
        switch (g_quickMenuCursor) {
            case 0:
                ps3ConfigSave();
                g_quickMenuOpen = 0;
                g_qmHoldBtn = 0;
                ps3InputSuppressUntilReleased(0, cur | PS3_BTN_CROSS);
                return;
            case 1:
                ps3ConfigSetVolume((cfg->masterVolume >= 150) ? 0 : (cfg->masterVolume + 10));
                break;
            case 2:
                ps3ConfigSetOverscan((cfg->overscanPercent >= 100) ? 85 : (cfg->overscanPercent + 1));
                break;
            case 3:
                ps3ConfigSetTexFilter((cfg->texFilter + 1) % 3);
                ps3ConfigApplyToEngine();
                break;
            case 4: {
                int fps = (cfg->targetFps == 20) ? 30 : ((cfg->targetFps == 30) ? 60 : 20);
                ps3ConfigSetTargetFps(fps);
                break;
            }
            case 5:
                ps3ConfigSetVsync(!cfg->vsyncEnabled);
                ps3ConfigApplyToEngine();
                break;
            case 6:
                ps3ConfigSetSwapSticks(!cfg->swapSticks);
                break;
            case 7:
                ps3TriggerImmediateSave();
                break;
            default:
                break;
        }
    }

    if (g_saveFeedbackTimer > 0) {
        g_saveFeedbackTimer--;
    }

    float sw = (float)ps3RsxGetWidth();
    float sh = (float)ps3RsxGetHeight();
    float mw = (sw >= 960.0f) ? 880.0f : (sw - 40.0f);
    float mh = (sh >= 580.0f) ? 520.0f : (sh - 32.0f);
    float ys = mh / 520.0f;
    float mx = (sw - mw) * 0.5f;
    float my = (sh - mh) * 0.5f;
    float textMaxW = mw - 56.0f;
    float hdrH = 60.0f * ys;
    float ftrH = 46.0f * ys;

    ps3RsxBeginOverlay();
    ps3RsxDrawRect(0.0f, 0.0f, sw, sh, 0x9806020C);
    ps3RsxDrawRect(mx - 3.0f, my - 3.0f, mw + 6.0f, mh + 6.0f, 0xFFE6B840);
    ps3RsxDrawRect(mx, my, mw, mh, 0xF2180B2C);
    ps3RsxDrawRect(mx, my, mw, hdrH, 0xFF321656);
    ps3RsxDrawRect(mx, my + hdrH - 2.0f, mw, 2.0f, 0xFFE6B840);

    drawFittedTextShadow(mx + 22.0f, my + 12.0f * ys, mw - 44.0f, 2.1f * ys, 0xFFFFDF6D,
                         "2SHIP2HARKINIAN PS3 - QUICK MENU");
    drawFittedTextShadow(mx + 22.0f, my + 37.0f * ys, mw - 44.0f, 1.4f * ys, 0xFFD7BFFF,
                         "PORT BY theheroGAC  |  HDD SAVES: /dev_hdd0/2ship2harkinian/saves");

    const char* filterNames[3] = { "Three-Point (N64)", "Linear (HD)", "Nearest (Pixel)" };
    char items[kQuickMenuNumItems][128];
    snprintf(items[0], sizeof(items[0]), "Resume Game");
    snprintf(items[1], sizeof(items[1]), "Master Audio Volume         : < %d%% >", (int)cfg->masterVolume);
    snprintf(items[2], sizeof(items[2]), "TV Screen Overscan          : < %d%% >", (int)cfg->overscanPercent);
    snprintf(items[3], sizeof(items[3]), "RSX 3D Texture Filter       : < %s >", filterNames[cfg->texFilter % 3]);
    snprintf(items[4], sizeof(items[4]), "Frame Rate (Interpolation)  : < %d FPS >", (int)cfg->targetFps);
    snprintf(items[5], sizeof(items[5]), "Vertical Sync (VSync)       : < %s >", cfg->vsyncEnabled ? "ON (60Hz)" : "OFF");
    snprintf(items[6], sizeof(items[6]), "Swap Analog Sticks          : < %s >", cfg->swapSticks ? "YES (L<->R)" : "NO (Standard)");
    snprintf(items[7], sizeof(items[7]), "Save Game and Settings to HDD Now");

    float iy = my + 76.0f * ys;
    float rowH = 34.0f * ys;
    float rowStep = 39.0f * ys;
    for (int i = 0; i < numItems; ++i) {
        int sel = (i == g_quickMenuCursor);
        if (sel) {
            ps3RsxDrawRect(mx + 18.0f, iy - 4.0f * ys, mw - 36.0f, rowH, 0xFF472078);
            ps3RsxDrawRect(mx + 18.0f, iy - 4.0f * ys, 5.0f, rowH, 0xFFFFDF6D);
        }
        uint32_t col = sel ? 0xFFFFE580 : 0xFFEAE2FF;
        drawFittedTextShadow(mx + 36.0f, iy + 5.0f * ys, textMaxW, 1.65f * ys, col, items[i]);
        iy += rowStep;
    }

    if (g_saveFeedbackTimer > 0) {
        float banH = 30.0f * ys;
        float banY = my + mh - ftrH - 42.0f * ys;
        ps3RsxDrawRect(mx + 22.0f, banY, mw - 44.0f, banH, 0xFF143D24);
        drawFittedTextShadow(mx + 36.0f, banY + 8.0f * ys, mw - 72.0f, 1.55f * ys, 0xFF66FF99,
                             "SAVED SUCCESSFULLY TO /dev_hdd0/2ship2harkinian/saves/!");
    }

    ps3RsxDrawRect(mx, my + mh - ftrH, mw, ftrH, 0xFF230E3D);
    ps3RsxDrawRect(mx, my + mh - ftrH, mw, 2.0f, 0xFFE6B840);
    drawFittedTextShadow(mx + 22.0f, my + mh - ftrH + 16.0f * ys, mw - 44.0f, 1.45f * ys, 0xFFFFE082,
                         "[X] Confirm  [D-PAD] Adjust  [O/SELECT] Close  [START] Save & Exit");
    ps3RsxEndOverlay();
}
