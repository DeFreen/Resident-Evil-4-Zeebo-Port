#ifndef RE4_ZEEBO_ENGINE_H
#define RE4_ZEEBO_ENGINE_H
#ifdef __cplusplus
extern "C" {
#endif

/* Start the recovered game entry as a cooperative KOS task when it is linked. */
int Re4Engine_Start(void);
int Re4Engine_State(void);
void Re4Engine_Fail(const char *message) __attribute__((noreturn));

#define RE4_ENGINE_ABSENT 0
#define RE4_ENGINE_RUNNING 1
#define RE4_ENGINE_RETURNED 2
#define RE4_ENGINE_FAILED (-1)
#ifdef __cplusplus
}
#endif

#endif
