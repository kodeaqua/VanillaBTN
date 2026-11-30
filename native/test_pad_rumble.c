#include <SDL3/SDL.h>
#include <libetc.h>
#include <psyz.h>
#include <stdio.h>
#include "pad_rumble.h"

/* PsyZ's SDL frame poll, normally reached through Psyz_PadsGet. */
void Psyz_PadsPoll(void);

typedef struct {
    Uint16 low, high;
    unsigned updates;
} MotorState;

static bool SDLCALL record_rumble(void *data, Uint16 low, Uint16 high) {
    MotorState *state = data;
    state->low = low;
    state->high = high;
    state->updates++;
    return true;
}

static bool set_virtual_input(SDL_Joystick *pad, bool held) {
    if (!SDL_SetJoystickVirtualButton(pad, SDL_GAMEPAD_BUTTON_EAST, held) ||
        !SDL_SetJoystickVirtualAxis(pad, SDL_GAMEPAD_AXIS_LEFTX, held ? INT16_MAX : 0)) {
        return false;
    }
    SDL_UpdateJoysticks();
    Psyz_PadsPoll();
    return true;
}

static bool pad_has_input(int port, bool held) {
    enum { STATUS = 0, BUTTONS_HIGH = 2, BUTTONS_LOW = 3, LEFT_X = 6, AXIS_CENTER = 128 };
    unsigned char frame[PSYZ_PAD_BUF_LEN];
    Psyz_PadsGet(port, (char *)frame, sizeof(frame));
    if (frame[STATUS] != 0) {
        return false;
    }
    const unsigned buttons = ~(frame[BUTTONS_HIGH] << 8 | frame[BUTTONS_LOW]);
    return ((buttons & PADRright) != 0) == held &&
           frame[LEFT_X] == (held ? UINT8_MAX : AXIS_CENTER);
}

static bool check_hotplug(SDL_JoystickID first, const SDL_VirtualJoystickDesc *desc) {
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(desc);
    SDL_Joystick *second = id ? SDL_OpenJoystick(id) : NULL;
    if (!second) {
        return false;
    }
    Psyz_PadsSetKind(0, 0, PSYZ_CTRL_ANALOG_PAD);
    Psyz_PadsSetKind(1, 0, PSYZ_CTRL_ANALOG_PAD);
    const bool suppresses_held = set_virtual_input(second, true) && pad_has_input(1, false);
    const bool accepts_fresh = set_virtual_input(second, false) && pad_has_input(1, false) &&
                               set_virtual_input(second, true) && pad_has_input(1, true);
    const bool unplugged = SDL_DetachVirtualJoystick(first);
    Psyz_PadsPoll();
    const bool stays_in_port = !pad_has_input(0, true) && pad_has_input(1, true);
    SDL_CloseJoystick(second);
    SDL_DetachVirtualJoystick(id);
    return suppresses_held && accepts_fresh && unplugged && stays_in_port;
}

int main(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "Could not initialize gamepads: %s\n", SDL_GetError());
        return 1;
    }

    MotorState motors = {0};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.Rumble = record_rumble;
    desc.userdata = &motors;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    int count = 0, port = -1;
    SDL_JoystickID *pads = SDL_GetGamepads(&count);
    for (int i = 0; pads && i < count; i++) {
        if (pads[i] == id) {
            port = i;
        }
    }
    SDL_free(pads);

    if (port < 0) {
        fprintf(stderr, "Could not attach virtual gamepad: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    PadInit(0);
    vanillabtn_pad_rumble(port, 1, 128);
    const bool starts = motors.updates == 1 && motors.low == 0x8080 && motors.high == UINT16_MAX;
    vanillabtn_pad_rumble(port, 0, 0);
    const bool stops = motors.updates == 2 && motors.low == 0 && motors.high == 0;
    bool hotplug = true;
    if (port == 0 && count == 1) {
        hotplug = check_hotplug(id, &desc);
    } else {
        puts("Hotplug fixture requires two unoccupied gamepad ports");
    }
    SDL_Quit();
    if (!starts || !stops) {
        fputs("Rumble did not forward both motor levels and the stop request\n", stderr);
        return 1;
    }
    if (!hotplug) {
        fputs("Hotplug forwarded stale input or moved the remaining gamepad to another port\n",
              stderr);
        return 1;
    }
    return 0;
}
