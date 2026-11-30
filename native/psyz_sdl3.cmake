# Prepare the shared SDL platform code used by both native renderers.
set(psyz_platform "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/platform")
set(psyz_sdl3_common "${psyz_platform}/sdl3_common.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${psyz_sdl3_common}")

function(patch_psyz_renderer source expected replacement description)
    string(FIND "${${source}}" "${expected}" first_match)
    string(FIND "${${source}}" "${expected}" last_match REVERSE)
    if(first_match LESS 0 OR NOT first_match EQUAL last_match)
        message(FATAL_ERROR "Expected one PsyZ patch location for ${description}.")
    endif()
    string(REPLACE "${expected}" "${replacement}" patched "${${source}}")
    set(${source} "${patched}" PARENT_SCOPE)
endfunction()

function(patch_psyz_renderer_section source begin end replacement description)
    string(FIND "${${source}}" "${begin}" first)
    string(FIND "${${source}}" "${end}" last)
    if(first LESS 0 OR last LESS_EQUAL first)
        message(FATAL_ERROR "Could not locate PsyZ section for ${description}.")
    endif()
    math(EXPR length "${last} - ${first}")
    string(SUBSTRING "${${source}}" ${first} ${length} section)
    patch_psyz_renderer(${source} "${section}" "${replacement}" "${description}")
    set(${source} "${${source}}" PARENT_SCOPE)
endfunction()

file(READ "${psyz_sdl3_common}" sdl3_common)
string(REPLACE "\r\n" "\n" sdl3_common "${sdl3_common}")

patch_psyz_renderer(sdl3_common [=[struct Gamepad {
    SDL_JoystickID id;
    SDL_Gamepad* dev;
    const char* name;
};]=] [=[enum { CENTER_LEFT_STICK = 1, CENTER_RIGHT_STICK = 2 };

struct Gamepad {
    SDL_JoystickID id;
    SDL_Gamepad* dev;
    const char* name;
    unsigned buttons_until_release;
    unsigned sticks_until_center;
};]=] "gamepad connection input state")
patch_psyz_renderer(sdl3_common "    gamepads[i].name = SDL_GetGamepadName(dev);"
    [=[    gamepads[i].name = SDL_GetGamepadName(dev);
    gamepads[i].buttons_until_release = ~0u;
    gamepads[i].sticks_until_center = CENTER_LEFT_STICK | CENTER_RIGHT_STICK;]=]
    "require a fresh press after a gamepad connects")
patch_psyz_renderer_section(sdl3_common "    for (; i + 1 < LEN(gamepads); i++) {"
    "    UpdatePlatformTouchControls();\n}\n\nvoid MyPadInit"
    [=[    /* Keep the other controllers on their original PS1 ports. */
    gamepads[i] = (struct Gamepad){0};
]=] "stable gamepad ports on unplug")
patch_psyz_renderer(sdl3_common "    return r;\n}\n\nstatic unsigned int SinglePadRead"
    [=[    g->buttons_until_release &= r;
    return r & ~g->buttons_until_release;
}

static unsigned int SinglePadRead]=] "filter held gamepad buttons and triggers")
patch_psyz_renderer(sdl3_common "static bool PortHasHostInput(int port) {"
    [=[static void FilterNewStick(struct Gamepad* pad, unsigned stick, unsigned char* x,
                           unsigned char* y) {
    enum { DEAD_LO = 92, DEAD_HI = 164, CENTER = 128 };
    if (!(pad->sticks_until_center & stick)) {
        return;
    }
    if (*x >= DEAD_LO && *x <= DEAD_HI && *y >= DEAD_LO && *y <= DEAD_HI) {
        pad->sticks_until_center &= ~stick;
    }
    *x = CENTER;
    *y = CENTER;
}

static bool PortHasHostInput(int port) {]=] "center a gamepad stick until it returns to neutral")
patch_psyz_renderer(sdl3_common "            ly = AxisToByte(SDL_GetGamepadAxis(d, SDL_GAMEPAD_AXIS_LEFTY));"
    [=[            ly = AxisToByte(SDL_GetGamepadAxis(d, SDL_GAMEPAD_AXIS_LEFTY));
            FilterNewStick(&gamepads[port], CENTER_RIGHT_STICK, &rx, &ry);
            FilterNewStick(&gamepads[port], CENTER_LEFT_STICK, &lx, &ly);]=] "filter newly connected sticks")
