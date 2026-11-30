if(NOT EXISTS "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/CMakeLists.txt"
   OR NOT EXISTS "${VANILLABTN_PSYZ_SOURCE_DIR}/external/SDL/CMakeLists.txt")
    message(FATAL_ERROR "Point VANILLABTN_PSYZ_SOURCE_DIR to a PsyZ checkout with SDL initialized.")
endif()

enable_language(CXX)
add_subdirectory("${VANILLABTN_PSYZ_SOURCE_DIR}/psyz" psyz EXCLUDE_FROM_ALL)
include(psyz_cd.cmake)
if(PSYZ_RENDERER STREQUAL "sdl3_gpu")
    include(psyz_gpu.cmake)
else()
    # Apply the hardware triangle limits before PsyZ sends packets to the renderer.
    set_property(SOURCE "${VANILLABTN_PSYZ_SOURCE_DIR}/psyz/src/psyz/libgpu.c"
        TARGET_DIRECTORY psyz APPEND PROPERTY COMPILE_DEFINITIONS
        Draw_PushPrim=vanillabtn_gpu_push_prim)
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

add_executable(vanillabtn_archive_test test_archive_read.c gpu_primitives.c
    "${PROJECT_SOURCE_DIR}/src/main/cd/afile.c")
target_include_directories(vanillabtn_archive_test PRIVATE ${VANILLABTN_INCLUDE_DIRS})
target_link_libraries(vanillabtn_archive_test PRIVATE psyz)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/archive-test")
add_test(NAME vanillabtn_archive_read COMMAND vanillabtn_archive_test
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/archive-test")
set_tests_properties(vanillabtn_archive_read PROPERTIES TIMEOUT 10)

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
