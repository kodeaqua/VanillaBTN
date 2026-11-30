#include "pad_rumble.h"

void vanillabtn_pad_rumble(int port, uint8_t motor, uint8_t force) {
    if ((unsigned)port >= SDL_arraysize(gamepads)) {
        return;
    }

    SDL_Gamepad *pad = gamepads[port].dev;
    if (pad && SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad),
                                     SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false)) {
        /* Let SDL expire the effect if the game stops polling. */
        enum { RUMBLE_TIMEOUT_MS = 100, FORCE_SCALE = UINT16_MAX / UINT8_MAX };
        SDL_RumbleGamepad(pad, force * FORCE_SCALE, motor ? UINT16_MAX : 0, RUMBLE_TIMEOUT_MS);
    }
}
