#ifndef RE4_ZEEBO_INPUT_H
#define RE4_ZEEBO_INPUT_H

#include "AEEShell.h"

#define RE4_ZEEBO_INPUT_LEFT   (1U << 0)
#define RE4_ZEEBO_INPUT_RIGHT  (1U << 1)
#define RE4_ZEEBO_INPUT_UP     (1U << 2)
#define RE4_ZEEBO_INPUT_DOWN   (1U << 3)
#define RE4_ZEEBO_INPUT_JUMP   (1U << 4)
#define RE4_ZEEBO_INPUT_ACTION (1U << 5)
#define RE4_ZEEBO_INPUT_START  (1U << 6)
#define RE4_ZEEBO_INPUT_BACK   (1U << 7)
#define RE4_ZEEBO_INPUT_X      (1U << 8)
#define RE4_ZEEBO_INPUT_Y      (1U << 9)
#define RE4_ZEEBO_INPUT_L      (1U << 10)
#define RE4_ZEEBO_INPUT_R      (1U << 11)

typedef struct Re4InputState {
    uint32 buttons;
    int8 stickX;
    int8 stickY;
} Re4InputState;

#ifdef __cplusplus
extern "C" {
#endif

void Re4Input_Init(void);
void Re4Input_SetKey(uint16 key, boolean down);
void Re4Input_TapKey(uint16 key);
boolean Re4Input_HidInit(IShell* shell);
void Re4Input_HidPoll(void);
void Re4Input_HidClose(void);
void Re4Input_GetState(Re4InputState* state);
void Re4Input_GetDiagnostics(char *text, int size);

#ifdef __cplusplus
}
#endif

#endif

