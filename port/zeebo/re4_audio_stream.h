#ifndef RE4_AUDIO_STREAM_H
#define RE4_AUDIO_STREAM_H

/* Do not include AEEShell.h here: its global CT_NONE enumerator conflicts
 * with Re4's CollisionType when this interface is consumed by C++. */
typedef struct _IShell IShell;

#ifdef __cplusplus
extern "C" {
#endif
int Re4AudioStream_Init(IShell *shell);
void Re4AudioStream_Push(const void *data, uint32 bytes);
uint32 Re4AudioStream_Buffered(void);
void Re4AudioStream_Clear(void);
int Re4AudioStream_Reopen(void);
/* Release the gameplay MediaPCM object before an FMV claims the audio
 * device, while keeping the shell handle so Reopen() can restore it. */
void Re4AudioStream_Suspend(void);
void Re4AudioStream_Reset(void);
void Re4AudioStream_Close(void);


#ifdef __cplusplus
}
#endif
#endif
