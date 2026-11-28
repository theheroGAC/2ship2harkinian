#ifndef PS3_DIAG_H
#define PS3_DIAG_H

#ifdef __cplusplus
extern "C" {
#endif

void ps3BootTrace(const char* msg);
void ps3BootTraceFmt(const char* fmt, ...);
const char* ps3BootTraceLast(void);
void ps3BootQueryMem(unsigned long long* outTotalKb, unsigned long long* outAvailKb, unsigned long long* outSbrkUsedKb, unsigned long long* outSbrkTotalKb);
void ps3UiShowFatalAndWait(const char* title, const char* line1, const char* line2, const char* line3);
void ps3WdBeat(uint32_t frame);
void ps3WdSet(uint32_t stage, uint32_t a, uint32_t b, const char* name);
uint32_t ps3WdFrame(void);
int ps3WdTraceWindow(void);

#ifdef __cplusplus
}
#endif

#endif
