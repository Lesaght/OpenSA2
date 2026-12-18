cmake_minimum_required(VERSION 3.25)
project(OpenSA2 LANGUAGES C CXX OBJC OBJCXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_OBJCXX_STANDARD 17)
set(CMAKE_XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2")
option(OPENSA2_RUNTIME_ONLY "Build the iOS interpreter without private game inputs" OFF)
if(OPENSA2_RUNTIME_ONLY)
    add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
endif()
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(private/SDL3-3.4.2 SDL EXCLUDE_FROM_ALL)
set(PNG private/libpng-1.6.55)
set(ZSTD private/zstd-1.5.7/lib)
set(MOJO private/mojoshader-d4b40d87737d770fd62f256f9e718a65d223504f)
set(GEN private/generated)
configure_file(${PNG}/scripts/pnglibconf.h.prebuilt ${CMAKE_BINARY_DIR}/pnglibconf.h COPYONLY)
file(GLOB DEPENDENCIES ${PNG}/png*.c ${ZSTD}/common/*.c ${ZSTD}/decompress/*.c ${MOJO}/profiles/*.c)
list(FILTER DEPENDENCIES EXCLUDE REGEX "/pngtest.c$")
add_library(Codecs STATIC ${DEPENDENCIES} ${MOJO}/mojoshader.c ${MOJO}/mojoshader_common.c)
target_compile_definitions(Codecs PUBLIC MOJOSHADER_NO_VERSION_INCLUDE PNG_ARM_NEON_OPT=0 ZSTD_DISABLE_ASM)
target_include_directories(Codecs PUBLIC ${PNG} ${MOJO} ${ZSTD} ${CMAKE_BINARY_DIR})
set(PLAY host/player)
if(NOT OPENSA2_RUNTIME_ONLY)
    file(GLOB HOT ${GEN}/hot*.cpp)
endif()
file(GLOB RT runtime/*.c)
list(FILTER RT EXCLUDE REGEX "/(function_table_impl|sa2_(win32|trap|cri_dsp|crt_x87|d3d9|dinput|locale|ninja_math|poll_handoff|text_language|tweaks|widescreen)).c$")
add_executable(OpenSA2 MACOSX_BUNDLE ios/main.mm ios/performance.mm ios/frame_channel.cpp ios/renderer.mm ios/core.cpp ios/music.cpp ${HOT} ${RT}
    runtime/sa2_ninja_math.c runtime/sa2_cri_dsp.c runtime/tweaks/analog-fix.c runtime/tweaks/practice-stage.c harness/replay/wrap_test_spawn.c runtime/tweaks/skip-intro.c ${GEN}/sa2_dinput.c ${GEN}/function_table_impl.c
    ${GEN}/recorder.c ${GEN}/sa2_d3d9.c ${GEN}/trap.c ${GEN}/sa2_locale.c ${GEN}/sa2_tweaks.c
    ${PLAY}/touch_overlay.cpp ${PLAY}/stream.cpp ${PLAY}/sha256.cpp ${PLAY}/texcodec.cpp ${PLAY}/mixer.cpp)
target_compile_definitions(OpenSA2 PRIVATE OPENSA2_IOS_CHANNEL)
if(OPENSA2_RUNTIME_ONLY)
    target_compile_definitions(OpenSA2 PRIVATE OPENSA2_RUNTIME_ONLY)
endif()
target_include_directories(OpenSA2 PRIVATE ${GEN} ios runtime host ${PLAY})
target_compile_options(OpenSA2 PRIVATE -ffp-contract=off "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
target_link_libraries(OpenSA2 PRIVATE SDL3::SDL3-static Codecs z "-framework UIKit" "-framework Foundation" "-framework Metal" "-framework QuartzCore" "-framework AVFoundation")
set_target_properties(OpenSA2 PROPERTIES
    XCODE_GENERATE_SCHEME YES
    XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
    XCODE_SCHEME_LAUNCH_CONFIGURATION Release
    XCODE_SCHEME_ENABLE_GPU_API_VALIDATION OFF
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "org.opensa2.local.ios"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
    XCODE_ATTRIBUTE_ENABLE_USER_SCRIPT_SANDBOXING NO
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/ios/Info.plist")
# Restore a locally selected signing team when regenerating the Xcode project.
if(OPENSA2_TEAM)
    set_property(TARGET OpenSA2 PROPERTY XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${OPENSA2_TEAM}")
endif()
add_custom_command(TARGET OpenSA2 POST_BUILD
    COMMAND /bin/bash "${CMAKE_CURRENT_SOURCE_DIR}/ios/assets.sh" "$<TARGET_BUNDLE_DIR:OpenSA2>" "${OPENSA2_RUNTIME_ONLY}" VERBATIM)

# Xcode may cache an older Debug scheme. Keep the CPU and mixer optimized
# even with debug symbols and breakpoints enabled.
target_compile_options(OpenSA2 PRIVATE "$<$<CONFIG:Debug>:-O2>")
target_compile_options(Codecs PRIVATE "$<$<CONFIG:Debug>:-O2>")
target_compile_options(SDL3-static PRIVATE "$<$<CONFIG:Debug>:-O2>")
