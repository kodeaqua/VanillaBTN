if(NOT EXISTS "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/CMakeLists.txt"
   OR NOT EXISTS "${VANILLABTN_PSYZ_SOURCE_DIR}/external/SDL/CMakeLists.txt")
    message(FATAL_ERROR "Point VANILLABTN_PSYZ_SOURCE_DIR to a PsyZ checkout with SDL initialized.")
endif()

enable_language(CXX)
add_subdirectory("${VANILLABTN_PSYZ_SOURCE_DIR}/psyz" psyz EXCLUDE_FROM_ALL)
include(psyz_cd.cmake)
include(psyz_sdl3.cmake)
if(PSYZ_RENDERER STREQUAL "sdl3_gpu")
    include(psyz_gpu.cmake)
else()
    # Apply the hardware triangle limits before PsyZ sends packets to the renderer.
    set_property(SOURCE "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz/libgpu.c"
        TARGET_DIRECTORY psyz APPEND PROPERTY COMPILE_DEFINITIONS
        Draw_PushPrim=vanillabtn_gpu_push_prim)
    # The pinned GL loader uses SDL's Khronos headers and the Windows OpenGL library.
    target_include_directories(psyz PRIVATE
        "${VANILLABTN_PSYZ_SOURCE_DIR}/external/SDL/src/video/khronos")
    foreach(property IN ITEMS LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(libraries psyz ${property})
        list(TRANSFORM libraries REPLACE "^(-l)?sdl3_gl32$" "opengl32")
        set_property(TARGET psyz PROPERTY ${property} "${libraries}")
    endforeach()
    set(psyz_gl_source "${psyz_platform}/sdl3_gl.c")
    set(native_gl_source "${CMAKE_CURRENT_BINARY_DIR}/psyz_sdl3_gl.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${psyz_gl_source}")
    file(READ "${psyz_gl_source}" gl_source)
    patch_psyz_renderer(gl_source "#include \"sdl3_common.h\""
        "#include \"vanillabtn_sdl3_common.h\"" "the OpenGL platform header")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/vanillabtn_sdl3_common.h"
        CONTENT "#line 1 \"psyz/src/platform/sdl3_common.h\"\n${sdl3_common}" @ONLY)
    file(CONFIGURE OUTPUT "${native_gl_source}" CONTENT [=[
#line 1 "psyz/src/platform/sdl3_gl.c"
@gl_source@
#include "psyz_sdl3_rumble.inc"
]=] @ONLY)
    get_target_property(psyz_sources psyz SOURCES)
    list(REMOVE_ITEM psyz_sources "src/platform/sdl3_gl.c")
    set_property(TARGET psyz PROPERTY SOURCES "${psyz_sources};${native_gl_source}")
    set_property(SOURCE "${native_gl_source}" TARGET_DIRECTORY psyz APPEND PROPERTY
        INCLUDE_DIRECTORIES "${psyz_platform}" "${CMAKE_CURRENT_LIST_DIR}")
endif()

# Reuse the PS1 manifests for source selection while linking the game as one host executable.
function(psx_exe name)
    cmake_parse_arguments(PARSE_ARGV 1 image ""
        "BASE;STACK;REGION_TEXT;GP;SDK_OBJECTS;SDK_PATCHES" "SOURCES;SMALL_COMMONS")
    list(TRANSFORM image_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    target_sources(vanillabtn PRIVATE ${image_SOURCES})
endfunction()

function(psx_overlay name)
    cmake_parse_arguments(PARSE_ARGV 1 image "OWN_COMMONS" "FILE;REGION" "SOURCES;GAP")
    list(TRANSFORM image_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    target_sources(vanillabtn PRIVATE ${image_SOURCES})
endfunction()

foreach(image IN LISTS VANILLABTN_IMAGE_DIRS)
    add_subdirectory("${PROJECT_SOURCE_DIR}/${image}" "${image}")
endforeach()
if(PSYZ_RENDERER STREQUAL "sdl3_gpu")
    vanillabtn_attach_model_projection()
endif()

list(TRANSFORM VANILLABTN_INCLUDE_DIRS PREPEND "${PROJECT_SOURCE_DIR}/")
target_include_directories(vanillabtn PRIVATE ${VANILLABTN_INCLUDE_DIRS} "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(vanillabtn PRIVATE VANILLABTN_HAS_GAME)
target_compile_options(vanillabtn PRIVATE -funsigned-char)
target_sources(vanillabtn PRIVATE card_file.c gpu_primitives.c kanji_font.c sdk_compat.c seq_player.c)
target_link_libraries(vanillabtn PRIVATE psyz gdi32)
set_source_files_properties("${PROJECT_SOURCE_DIR}/src/main/main.c"
    PROPERTIES COMPILE_DEFINITIONS "main=vanillabtn_game_main")

add_executable(vanillabtn_gpu_test test_gpu_primitives.c gpu_primitives.c)
target_link_libraries(vanillabtn_gpu_test PRIVATE psyz)
add_test(NAME vanillabtn_gpu_primitives COMMAND vanillabtn_gpu_test)

add_executable(vanillabtn_pad_rumble_test test_pad_rumble.c gpu_primitives.c)
target_link_libraries(vanillabtn_pad_rumble_test PRIVATE psyz)
add_test(NAME vanillabtn_pad_rumble COMMAND vanillabtn_pad_rumble_test)

add_executable(vanillabtn_archive_test test_archive_read.c gpu_primitives.c
    "${PROJECT_SOURCE_DIR}/src/main/cd/afile.c"
    "${PROJECT_SOURCE_DIR}/src/main/graphics/frame_buffers.c")
target_include_directories(vanillabtn_archive_test PRIVATE ${VANILLABTN_INCLUDE_DIRS})
target_link_libraries(vanillabtn_archive_test PRIVATE psyz)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/archive-test")
add_test(NAME vanillabtn_archive_read COMMAND vanillabtn_archive_test
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/archive-test")
set_tests_properties(vanillabtn_archive_read PROPERTIES TIMEOUT 10
    ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")

if(PSYZ_RENDERER STREQUAL "sdl3_gpu")
    add_executable(vanillabtn_gpu_pixel_test test_gpu_pixels.c gpu_primitives.c)
    target_link_libraries(vanillabtn_gpu_pixel_test PRIVATE psyz)
    add_test(NAME vanillabtn_gpu_pixels COMMAND vanillabtn_gpu_pixel_test)
    set_tests_properties(vanillabtn_gpu_pixels PROPERTIES TIMEOUT 15)
endif()

add_executable(vanillabtn_card_test test_card_file.c card_file.c)
add_test(NAME vanillabtn_card_file COMMAND vanillabtn_card_test)

add_executable(vanillabtn_kanji_test test_kanji_font.c kanji_font.c)
target_link_libraries(vanillabtn_kanji_test PRIVATE gdi32)
add_test(NAME vanillabtn_kanji_font COMMAND vanillabtn_kanji_test)
