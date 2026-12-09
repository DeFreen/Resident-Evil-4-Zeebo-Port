#include "AEEVCodes.h"
#include "AEEStdLib.h"
#include "AEEHID.bid"
#include "AEEIHID.h"
#include "AEEHIDDevice_Joystick.h"
#include "AEEISignalCBFactory.h"
#include "AEESignalCBFactory.bid"
#include "re4_runtime.h"

#include "re4_input.h"

static Re4InputState sInput;
static boolean sKeyLeft;
static boolean sKeyRight;
static boolean sKeyUp;
static boolean sKeyDown;
static uint32 sKeyButtons;
static IHID* sHid;
static IHIDDevice* sHidDevice;
static uint32 sHidButtons;
static int8 sHidStickX;
static int8 sHidStickY;
static ISignalCtl *sHidSignal;
static uint32 sHidEvents, sTapButtons;
static int sPollState, sPollMismatch;
static uint32 sInputReads, sInputChanges, sLastReadButtons;

static void Re4Input_HidEvent(void *context);

static int8 Re4Input_NormalizeAxis(int value, int minimum, int maximum)
{
    int32 center;
    int32 halfRange;
    int32 delta;
    int32 deadZone;
    int32 scaled;

    if (maximum <= minimum) return 0;
    center = ((int32)minimum + (int32)maximum) / 2;
    halfRange = ((int32)maximum - (int32)minimum) / 2;
    if (halfRange <= 0) return 0;
    delta = (int32)value - center;
    deadZone = halfRange / 8;
    if (deadZone < 2) deadZone = 2;
    /* Some HID drivers expose a narrow or effectively digital range.  In
       that case the dead zone can consume the whole half-range; avoid a
       zero/negative divisor and treat the axis as centered. */
    if (deadZone >= halfRange) return 0;
    if (delta > -deadZone && delta < deadZone) return 0;
    if (delta < 0) {
        scaled = (delta + deadZone) * 127 / (halfRange - deadZone);
        if (scaled < -127) scaled = -127;
    } else {
        scaled = (delta - deadZone) * 127 / (halfRange - deadZone);
        if (scaled > 127) scaled = 127;
    }
    return (int8)scaled;
}

static uint32 Re4Input_HidButtonBit(int uid)
{
    switch (uid) {
        case AEEUID_HIDJoystick_DPad_Left:  return RE4_ZEEBO_INPUT_LEFT;
        case AEEUID_HIDJoystick_DPad_Right: return RE4_ZEEBO_INPUT_RIGHT;
        case AEEUID_HIDJoystick_DPad_Up:    return RE4_ZEEBO_INPUT_UP;
        case AEEUID_HIDJoystick_DPad_Down:  return RE4_ZEEBO_INPUT_DOWN;
        case AEEUID_HIDJoystick_Button_1:   return RE4_ZEEBO_INPUT_ACTION;
        case AEEUID_HIDJoystick_Button_2:   return RE4_ZEEBO_INPUT_JUMP;
        case AEEUID_HIDJoystick_Button_3:   return RE4_ZEEBO_INPUT_X;
        case AEEUID_HIDJoystick_Button_4:   return RE4_ZEEBO_INPUT_Y;
        case AEEUID_HIDJoystick_Start:      return RE4_ZEEBO_INPUT_START;
        case AEEUID_HIDJoystick_Back:       return RE4_ZEEBO_INPUT_BACK;
        case AEEUID_HIDJoystick_Left_Shoulder_Upper:
        case AEEUID_HIDJoystick_Left_Shoulder_Lower:
            return RE4_ZEEBO_INPUT_L;
        case AEEUID_HIDJoystick_Right_Shoulder_Upper:
        case AEEUID_HIDJoystick_Right_Shoulder_Lower:
            return RE4_ZEEBO_INPUT_R;
        default: return 0;
    }
}

static void Re4Input_RebuildButtons(void)
{
    sInput.buttons = sHidButtons | sKeyButtons;
    if (sKeyLeft) sInput.buttons |= RE4_ZEEBO_INPUT_LEFT;
    if (sKeyRight) sInput.buttons |= RE4_ZEEBO_INPUT_RIGHT;
    if (sKeyUp) sInput.buttons |= RE4_ZEEBO_INPUT_UP;
    if (sKeyDown) sInput.buttons |= RE4_ZEEBO_INPUT_DOWN;
    if (sHidStickX < -32) sInput.buttons |= RE4_ZEEBO_INPUT_LEFT;
    if (sHidStickX > 32) sInput.buttons |= RE4_ZEEBO_INPUT_RIGHT;
    if (sHidStickY > 32) sInput.buttons |= RE4_ZEEBO_INPUT_UP;
    if (sHidStickY < -32) sInput.buttons |= RE4_ZEEBO_INPUT_DOWN;
}

static void Re4Input_RebuildStick(void)
{
    int8 keyX = (int8)((sKeyRight ? 80 : 0) - (sKeyLeft ? 80 : 0));
    int8 keyY = (int8)((sKeyUp ? 80 : 0) - (sKeyDown ? 80 : 0));
    sInput.stickX = keyX != 0 ? keyX : sHidStickX;
    sInput.stickY = keyY != 0 ? keyY : sHidStickY;
}

void Re4Input_Init(void)
{
    Re4Input_HidClose();
    MEMSET(&sInput, 0, sizeof(sInput));
    sKeyLeft = FALSE;
    sKeyRight = FALSE;
    sKeyUp = FALSE;
    sKeyDown = FALSE;
    sKeyButtons = 0;
    sTapButtons = 0;
    sInputReads = sInputChanges = sLastReadButtons = 0;
    sHidStickX = 0;
    sHidStickY = 0;
    sInput.stickX = 0;
    sInput.stickY = 0;
}

void Re4Input_SetKey(uint16 key, boolean down)
{
    uint32 before = sInput.buttons;
    switch (key) {
        case AVK_LEFT:  sKeyLeft = down; break;
        case AVK_RIGHT: sKeyRight = down; break;
        case AVK_UP:    sKeyUp = down; break;
        case AVK_DOWN:  sKeyDown = down; break;
        case AVK_GP_1:
        case AVK_GP_3:
            if (down) sKeyButtons |= RE4_ZEEBO_INPUT_ACTION;
            else sKeyButtons &= ~RE4_ZEEBO_INPUT_ACTION;
            break;
        case AVK_GP_2:
        case AVK_GP_4:
        case AVK_SELECT:
        case AVK_STAR:
            if (down) sKeyButtons |= RE4_ZEEBO_INPUT_JUMP;
            else sKeyButtons &= ~RE4_ZEEBO_INPUT_JUMP;
            break;
        case AVK_SEND:
            if (down) sKeyButtons |= RE4_ZEEBO_INPUT_START;
            else sKeyButtons &= ~RE4_ZEEBO_INPUT_START;
            break;
        case AVK_SOFT2:
            if (down) sKeyButtons |= RE4_ZEEBO_INPUT_BACK;
            else sKeyButtons &= ~RE4_ZEEBO_INPUT_BACK;
            break;
        default:
            break;
    }
    Re4Input_RebuildStick();
    Re4Input_RebuildButtons();
    if (down) sTapButtons |= sInput.buttons & ~before;
}

void Re4Input_TapKey(uint16 key)
{
    uint32 heldButtons = sKeyButtons;
    boolean left = sKeyLeft, right = sKeyRight, up = sKeyUp, down = sKeyDown;
    Re4Input_SetKey(key, TRUE);
    sKeyButtons = heldButtons;
    sKeyLeft = left; sKeyRight = right; sKeyUp = up; sKeyDown = down;
    Re4Input_RebuildStick();
    Re4Input_RebuildButtons();
}

static void Re4Input_HidEvent(void *context)
{
    AEEHIDButtonInfo info;
    uint32 stamp, bit;
    boolean dropped;
    (void)context;
    if (!sHidDevice || !sHidSignal) return;
    for (;;) {
        MEMSET(&info, 0, sizeof(info));
        stamp = 0;
        dropped = FALSE;
        if (IHIDDevice_GetNextButtonEvent(sHidDevice, &info, &stamp, &dropped) != SUCCESS) break;
        if (dropped) sHidEvents = 0;
        bit = Re4Input_HidButtonBit(info.nButtonUID);
        if (info.nState) {
            sHidEvents |= bit;
            sTapButtons |= bit;
        }
        else sHidEvents &= ~bit;
    }
    ISignalCtl_Enable(sHidSignal);
}

boolean Re4Input_HidInit(IShell* shell)
{
    int handles[4];
    int required = 0;
    int count;
    int i;
    ISignalCBFactory *factory = NULL;
    char diagnostic[96];

    Re4Input_HidClose();
    if (shell == NULL || ISHELL_CreateInstance(shell, AEECLSID_HID,
                                                (void**)&sHid) != SUCCESS ||
        sHid == NULL)
        goto fail;
    if (IHID_GetConnectedDevices(sHid, AEEUID_HID_Joystick_Device,
                                 NULL, 0, &required) != SUCCESS || required <= 0)
        goto fail;
    count = required > 4 ? 4 : required;
    if (IHID_GetConnectedDevices(sHid, AEEUID_HID_Joystick_Device,
                                 handles, count, &required) != SUCCESS)
        goto fail;
    for (i = 0; i < count; ++i)
        if (IHID_CreateDevice(sHid, handles[i], &sHidDevice) == SUCCESS && sHidDevice) break;
    if (!sHidDevice) goto fail;
    if (ISHELL_CreateInstance(shell, AEECLSID_SignalCBFactory, (void **)&factory) == SUCCESS && factory) {
        if (ISignalCBFactory_CreateSignal(factory, Re4Input_HidEvent, NULL, NULL, &sHidSignal) == SUCCESS) {
            if (IHIDDevice_RegisterForButtonEvent(sHidDevice, (ISignal *)sHidSignal) != SUCCESS) {
                ISignalCtl_Detach(sHidSignal);
                ISignalCtl_Release(sHidSignal);
                sHidSignal = NULL;
            }
        }
        ISignalCBFactory_Release(factory);
    }
    sPollState = sHidSignal ? 0 : 1;
    sPollMismatch = 0;
    SNPRINTF(diagnostic, sizeof(diagnostic), "INPUT: HID connected, button events=%d", sHidSignal != NULL);
    Re4Zeebo_Log(diagnostic);
    sHidStickX = 0;
    sHidStickY = 0;
    return TRUE;

fail:
    Re4Zeebo_Log("INPUT: HID unavailable; using BREW key events");
    Re4Input_HidClose();
    return FALSE;
}

void Re4Input_HidPoll(void)
{
    AEEHIDButtonInfo info;
    AEEHIDPositionInfo position;
    AEEHIDPositionInfo minimum;
    AEEHIDPositionInfo maximum;
    int count = 0;
    int i;
    int known = 0;
    uint32 polled = 0;

    if (sHidDevice == NULL ||
        IHIDDevice_GetNumberOfButtons(sHidDevice, &count) != SUCCESS) {
        sHidButtons = sHidEvents;
        sHidStickX = 0;
        sHidStickY = 0;
        Re4Input_RebuildStick();
        Re4Input_RebuildButtons();
        return;
    }
    if (count > 64) count = 64;
    for (i = 0; sPollState >= 0 && i <= count; ++i) {
        MEMSET(&info, 0, sizeof(info));
        if (IHIDDevice_GetButtonInfo(sHidDevice, i, &info) == SUCCESS) {
            uint32 bit = Re4Input_HidButtonBit(info.nButtonUID);
            if (bit) ++known;
            if (info.nState) polled |= bit;
        }
    }
    if (sPollState >= 0 && !known) sPollState = -1;
    if (sPollState == 0 && sHidEvents) {
        if (polled & sHidEvents) sPollState = 1;
        else if (++sPollMismatch >= 3) sPollState = -1;
    }
    sHidButtons = sPollState == 1 ? polled : sHidEvents;
    MEMSET(&position, 0, sizeof(position));
    MEMSET(&minimum, 0, sizeof(minimum));
    MEMSET(&maximum, 0, sizeof(maximum));
    if (IHIDDevice_GetPositionState(sHidDevice, &position) == SUCCESS &&
        IHIDDevice_GetMinPositionInfo(sHidDevice, &minimum) == SUCCESS &&
        IHIDDevice_GetMaxPositionInfo(sHidDevice, &maximum) == SUCCESS) {
        sHidStickX = Re4Input_NormalizeAxis(position.nX, minimum.nX,
                                                maximum.nX);
        sHidStickY = (int8)-Re4Input_NormalizeAxis(position.nY,
                                                        minimum.nY,
                                                        maximum.nY);
    } else {
        sHidStickX = 0;
        sHidStickY = 0;
    }
    Re4Input_RebuildStick();
    Re4Input_RebuildButtons();
}

void Re4Input_HidClose(void)
{
    if (sHidSignal) {
        ISignalCtl_Detach(sHidSignal);
        ISignalCtl_Release(sHidSignal);
        sHidSignal = NULL;
    }
    sHidEvents = 0;
    sHidButtons = 0;
    sHidStickX = 0;
    sHidStickY = 0;
    Re4Input_RebuildStick();
    Re4Input_RebuildButtons();
    if (sHidDevice != NULL) {
        IHIDDevice_Release(sHidDevice);
        sHidDevice = NULL;
    }
    if (sHid != NULL) {
        IHID_Release(sHid);
        sHid = NULL;
    }
}

void Re4Input_GetState(Re4InputState* state)
{
    if (state != NULL) {
        *state = sInput;
        state->buttons |= sTapButtons;
        sTapButtons = 0;
        ++sInputReads;
        if (state->buttons != sLastReadButtons) ++sInputChanges;
        sLastReadButtons = state->buttons;
    }
}

void Re4Input_GetDiagnostics(char *text, int size)
{
    if (!text || size <= 0) return;
    SNPRINTF(text, size, "hid=%d poll=%d input_reads=%lu input_changes=%lu buttons=0x%lx",
             sHidDevice != NULL, sPollState, (unsigned long)sInputReads,
             (unsigned long)sInputChanges, (unsigned long)sLastReadButtons);
}

