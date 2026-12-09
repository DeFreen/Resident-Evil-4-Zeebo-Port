#include "AEE.h"
#include "AEEMedia.h"
#include "AEEMediaFormats.h"
#include "AEEIAStream.h"
#include "AEESource.h"
#include "AEEFile.h"
#include "AEEStdLib.h"
#include "re4_audio_stream.h"

#define RE4_AUDIO_RING_SIZE 65536
#define RE4_AUDIO_MAX_QUEUED 49152
#define RE4_AUDIO_PREBUFFER 16384
#define RE4_AUDIO_FETCH_SIZE 4096
/* FMV decoding can occupy the BREW event loop for a few video updates.
   Give its independent PCM lane enough history to cross those peaks without
   starving MediaPCM; gameplay keeps the smaller ring above. */

typedef struct Re4AStream {
    AEEVTBL(IAStream) *pvt;
    uint32 refs;
    void (*notify)(void *);
    void *user;
    void (*pendingNotify)(void *);
    void *pendingUser;
    boolean inNotify;
    boolean notifyScheduled;
} Re4AStream;

static Re4AStream sStream;
static IShell *sShell;
static ISourceUtil *sUtil;
static ISource *sSource;
static IMedia *sMedia;
static AEEMediaWaveSpec sSpec;
static byte sRing[RE4_AUDIO_RING_SIZE];
static uint32 sRead, sWrite, sUsed, sWanted;
static boolean sReady, sPlaying;

static void notifyDeferred(void *unused);

static void scheduleNotify(void) {
    if (!sShell || !sStream.notify || sStream.notifyScheduled) return;
    sStream.notifyScheduled = TRUE;
    ISHELL_SetTimer(sShell, 0, notifyDeferred, 0);
}

static Re4AStream *castStream(IAStream *stream) {
    return (Re4AStream *)(void *)stream;
}

static uint32 streamAddRef(IAStream *stream) {
    return ++castStream(stream)->refs;
}

static uint32 streamRelease(IAStream *stream) {
    Re4AStream *self = castStream(stream);
    if (self->refs) --self->refs;
    return self->refs;
}

static void streamReadable(IAStream *stream, void (*fn)(void *), void *user) {
    Re4AStream *self = castStream(stream);
    if (self->inNotify) {
        self->pendingNotify = fn;
        self->pendingUser = user;
        return;
    }
    self->notify = fn;
    self->user = user;
    if (fn && sWanted && sUsed >= sWanted) scheduleNotify();
}

static int32 streamRead(IAStream *stream, void *dst, uint32 wanted) {
    uint32 first;
    (void)stream;
    sWanted = wanted;
    if (!dst || !wanted) return 0;
    if (sUsed < wanted) return AEE_STREAM_WOULDBLOCK;
    first = RE4_AUDIO_RING_SIZE - sRead;
    if (first > wanted) first = wanted;
    MEMCPY(dst, sRing + sRead, first);
    if (wanted > first) MEMCPY((byte *)dst + first, sRing, wanted - first);
    sRead = (sRead + wanted) % RE4_AUDIO_RING_SIZE;
    sUsed -= wanted;
    return (int32)wanted;
}

static void streamCancel(IAStream *stream, void (*fn)(void *), void *user) {
    (void)stream; (void)fn; (void)user;
}

static AEEVTBL(IAStream) sVtable = {
    streamAddRef, streamRelease, streamReadable, streamRead, streamCancel
};

static void notifyDeferred(void *unused) {
    void (*fn)(void *);
    void *user;
    (void)unused;
    sStream.notifyScheduled = FALSE;
    if (!sStream.notify || !sWanted || sUsed < sWanted) return;
    fn = sStream.notify;
    user = sStream.user;
    sStream.notify = 0;
    sStream.user = 0;
    sStream.inNotify = TRUE;
    fn(user);
    sStream.inNotify = FALSE;
    if (sStream.pendingNotify) {
        sStream.notify = sStream.pendingNotify;
        sStream.user = sStream.pendingUser;
        sStream.pendingNotify = 0;
        sStream.pendingUser = 0;
    }
    if (sStream.notify && sWanted && sUsed >= sWanted) scheduleNotify();
}

int Re4AudioStream_Init(IShell *shell) {
    AEEMediaDataEx mediaData;
    int result;
    Re4AudioStream_Close();
    if (!shell) return FALSE;
    sShell = shell;
    MEMSET(&sStream, 0, sizeof(sStream));
    sStream.pvt = &sVtable;
    sStream.refs = 1;
    result = ISHELL_CreateInstance(shell, AEECLSID_SOURCEUTIL, (void **)&sUtil);
    if (result != SUCCESS || !sUtil) goto fail;
    result = ISOURCEUTIL_SourceFromAStream(sUtil, (IAStream *)(void *)&sStream, &sSource);
    if (result != SUCCESS || !sSource) goto fail;
    ISOURCEUTIL_Release(sUtil);
    sUtil = 0;
    result = ISHELL_CreateInstance(shell, AEECLSID_MEDIAPCM, (void **)&sMedia);
    if (result != SUCCESS || !sMedia) goto fail;
    MEMSET(&sSpec, 0, sizeof(sSpec));
    sSpec.wSize = sizeof(sSpec);
    sSpec.clsMedia = AEECLSID_MEDIAPCM;
    sSpec.wChannels = 2;
    sSpec.dwSamplesPerSec = 22050;
    sSpec.wBitsPerSample = 16;
    sSpec.bUnsigned = FALSE;
    MEMSET(&mediaData, 0, sizeof(mediaData));
    mediaData.clsData = MMD_ISOURCE;
    mediaData.pData = sSource;
    mediaData.dwStructSize = sizeof(mediaData);
    mediaData.bRaw = TRUE;
    mediaData.pSpec = &sSpec;
    mediaData.dwSpecSize = sizeof(sSpec);
    mediaData.dwBufferSize = RE4_AUDIO_FETCH_SIZE;
    /* Gameplay and FMV use different MediaPCM objects and are never mixed in
       this stream.  Some Zeebo firmware rejects channel share for an
       MMD_ISOURCE object; that optional call must never disable gameplay
       audio. */
    (void)IMEDIA_EnableChannelShare(sMedia, FALSE);
    result = IMEDIA_SetMediaDataEx(sMedia, &mediaData, 1);
    if (result != SUCCESS) goto fail;
    sReady = TRUE;
    return TRUE;
fail:
    Re4AudioStream_Close();
    return FALSE;
}

void Re4AudioStream_Push(const void *data, uint32 bytes) {
    uint32 freeBytes, drop, first;
    if (!sReady || !data || !bytes) return;
    if (bytes > RE4_AUDIO_RING_SIZE) {
        data = (const byte *)data + bytes - RE4_AUDIO_RING_SIZE;
        bytes = RE4_AUDIO_RING_SIZE;
    }
    if (sUsed + bytes > RE4_AUDIO_MAX_QUEUED) {
        drop = sUsed + bytes - RE4_AUDIO_MAX_QUEUED;
        if (drop > sUsed) drop = sUsed;
        sRead = (sRead + drop) % RE4_AUDIO_RING_SIZE;
        sUsed -= drop;
    }
    freeBytes = RE4_AUDIO_RING_SIZE - sUsed;
    if (bytes > freeBytes) {
        drop = bytes - freeBytes;
        sRead = (sRead + drop) % RE4_AUDIO_RING_SIZE;
        sUsed -= drop;
    }
    first = RE4_AUDIO_RING_SIZE - sWrite;
    if (first > bytes) first = bytes;
    MEMCPY(sRing + sWrite, data, first);
    if (bytes > first) MEMCPY(sRing, (const byte *)data + first, bytes - first);
    sWrite = (sWrite + bytes) % RE4_AUDIO_RING_SIZE;
    sUsed += bytes;
    if (sStream.notify && sWanted && sUsed >= sWanted) scheduleNotify();
    if (!sPlaying && sUsed >= RE4_AUDIO_PREBUFFER &&
        IMEDIA_Play(sMedia) == SUCCESS) sPlaying = TRUE;
}

uint32 Re4AudioStream_Buffered(void) { return sUsed; }

void Re4AudioStream_Clear(void) {
    /* Keep the IAStream readable callback intact while MediaPCM is playing.
       The FMV/game handoff only discards queued samples; removing the
       callback here leaves MediaPCM blocked forever on the first gameplay
       refill. */
    sRead = sWrite = sUsed = 0;
}

int Re4AudioStream_Reopen(void) {
    IShell *shell = sShell;
    if (!shell) return FALSE;
    Re4AudioStream_Close();
    return Re4AudioStream_Init(shell);
}

void Re4AudioStream_Suspend(void) {
    if (sShell) ISHELL_CancelTimer(sShell, notifyDeferred, 0);
    if (sMedia) {
        (void)IMEDIA_Stop(sMedia);
        IMEDIA_Release(sMedia);
        sMedia = 0;
    }
    if (sSource) {
        ISOURCE_Release(sSource);
        sSource = 0;
    }
    if (sUtil) {
        ISOURCEUTIL_Release(sUtil);
        sUtil = 0;
    }
    MEMSET(&sStream, 0, sizeof(sStream));
    sRead = sWrite = sUsed = sWanted = 0;
    sReady = sPlaying = FALSE;
}

void Re4AudioStream_Reset(void) {
    if (sMedia) IMEDIA_Stop(sMedia);
    if (sShell) ISHELL_CancelTimer(sShell, notifyDeferred, 0);
    sStream.notify = 0;
    sStream.user = 0;
    sStream.pendingNotify = 0;
    sStream.pendingUser = 0;
    sStream.inNotify = FALSE;
    sStream.notifyScheduled = FALSE;
    Re4AudioStream_Clear();
    sWanted = 0;
    sPlaying = FALSE;
}

void Re4AudioStream_Close(void) {
    Re4AudioStream_Suspend();
    sShell = 0;
}

