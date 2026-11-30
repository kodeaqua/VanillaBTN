#include <SDL3/SDL.h>
#include <libetc.h>
#include <stdio.h>
#include "pad_rumble.h"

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

int main(void) {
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
    SDL_DetachVirtualJoystick(id);
    SDL_Quit();
    if (!starts || !stops) {
        fputs("Rumble did not forward both motor levels and the stop request\n", stderr);
        return 1;
    }
    return 0;
}
