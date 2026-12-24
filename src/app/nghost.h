#ifndef NGHOST_H
#define NGHOST_H
void nghostInit();
void nghostLog(const char *s);
void nghostResetRun();
void nghostRequestQuit();
void nghostPushKey(int scan, int down);
unsigned nghostFrameSeq();
void nghostCopyFrame(unsigned short *dst);               // 176x208 RGB565
bool nghostDecodePending(char *path, int size);
void nghostDecodeDone(int err, int w, int h, unsigned *rgba);
void nghostFreeCode();
bool nghostStart(const char *dir, const char *app, const char *names);
int nghostPoll();
void nghostStop();
bool nghostRunning();
void nghostAudioPump();
void nghostAudioClose();
void nghostSetMute(bool m);
void nghostSetBackground(bool b);
void nghostSetVolume(int percent);
void nghostAudioNewGame();            // forget the last game's sound state
const char *nghostAudioStatus();      // one line for the bug report
void *nghostAlloc(unsigned n);
void nghostHoldStart();
void nghostHoldStop();
int nghostHoldRaw();
void nghostRawTouch(int type, int ptr, int x, int y);
void nghostRawKey(int scan, int down);
void nghostVolumeKeysStart();
int nghostVolumeSteps();
void nghostVolumeInject(int n);
#endif
