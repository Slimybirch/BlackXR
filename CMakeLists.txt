# Black (original Xbox), statically recompiled, as an Android library: libmain.so, loaded by SDL's activity.
# The x86 code is recompiled on the PC first (build.bat): this build takes generated/game as it is, with the SDK's
# portable runtime, the game's sources in src and the Android host in native.

cmake_minimum_required(VERSION 3.22)
project(black_android LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(REPO ${CMAKE_CURRENT_SOURCE_DIR})
set(NATIVE ${CMAKE_CURRENT_SOURCE_DIR}/native)
set(GAME ${CMAKE_CURRENT_SOURCE_DIR}/src)  # the game's hooks, sound, Direct3D 8 and settings

# the SDK: sdk/ in the repo, a checkout beside it, else downloaded
include(FetchContent)
if(EXISTS ${REPO}/sdk/cmake/XbeRecomp.cmake)
    set(SDK ${REPO}/sdk)
elseif(EXISTS ${REPO}/ref/XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    # blackquest: the gitignored reading checkout in ref/, at the same pinned commit as below
    set(SDK ${REPO}/ref/XboxXBE-Recomp)
elseif(EXISTS ${REPO}/../XboxXBE-Recomp/cmake/XbeRecomp.cmake)
    get_filename_component(SDK ${REPO}/../XboxXBE-Recomp ABSOLUTE)
else()
    # pinned: the SDK's main moved to game code built into a DLL at first start (Windows), which this port's
    # recompiler step and libmain.so do not take; this is the commit v1.5.0 was built with
    FetchContent_Declare(xbe_sdk GIT_REPOSITORY https://github.com/TGP482/XboxXBE-Recomp.git
                         GIT_TAG 99078b119b5d5e0d1d6afb1390e29437c0c984c0)
    FetchContent_MakeAvailable(xbe_sdk)
    set(SDK ${xbe_sdk_SOURCE_DIR})
endif()

# the recompiled code and the xbe it came from
set(XBE_GENERATED ${REPO}/generated/game CACHE PATH "the recompiled code of default.xbe")
set(XBE_IMAGE ${REPO}/assets/default.xbe CACHE FILEPATH "the xbe it was recompiled from")
set(GEN ${XBE_GENERATED})
set(XBE ${XBE_IMAGE})
# blackquest: BLACKQUEST_ONDEVICE builds all but the recompiled code, as a static host library the headset links with
# the game's code it recompiles and compiles itself (ondevice/). Nothing of the game is built here: of generated/
# only image_symbols.h is read (names and addresses from config/game.toml), and the xbe's sha1 is the us release's
option(BLACKQUEST_ONDEVICE "build the host library for the on-device game build" OFF)
set(BLACKQUEST_IMAGE_SHA1 c5bfed25449c8212d7a976f15246e87ead57713f CACHE STRING
    "on-device: the sha1 (cert patch undone) of the xbe the headset recompiles")
set(BLACKQUEST_HOSTKIT_DIR ${CMAKE_CURRENT_BINARY_DIR}/hostkit CACHE PATH "on-device: where the host kit goes")
if(BLACKQUEST_ONDEVICE)
    if(NOT EXISTS ${GEN}/image_symbols.h)
        message(FATAL_ERROR "On-device host: ${GEN}/image_symbols.h is needed (xbe_recomp writes it from config/game.toml)")
    endif()
    # alone in an include folder of its own, so no other generated file can be reached
    configure_file(${GEN}/image_symbols.h ${CMAKE_CURRENT_BINARY_DIR}/ondevice_gen/image_symbols.h COPYONLY)
    set(GEN ${CMAKE_CURRENT_BINARY_DIR}/ondevice_gen)
    set(GEN_SOURCES)
    set(xbe_sha1 ${BLACKQUEST_IMAGE_SHA1})
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
else()
if(NOT EXISTS ${GEN}/x86_func_mapping.cpp OR NOT EXISTS ${XBE})
    message(FATAL_ERROR "No recompiled code: put the game in assets/ or iso/ and run build.bat, it writes generated/game")
endif()
file(STRINGS ${REPO}/config/game.toml GAME_PARTITIONS REGEX "^partitions *=")
string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
math(EXPR last "${GAME_PARTITIONS} - 1")
set(GEN_SOURCES ${GEN}/x86_func_mapping.cpp)
foreach(i RANGE ${last})
    list(APPEND GEN_SOURCES ${GEN}/x86_recomp.${i}.cpp)
endforeach()
# the xbe's sha1 with the dump tool's region/media patch undone (tools/xbe_sha1.py; game_files.cpp hashes alike):
# a patched dump and a stock one of the us release build the same check
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/xbe_sha1.py ${XBE}
                OUTPUT_VARIABLE xbe_sha1 OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${XBE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/xbe_sha1.py)
endif()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/image_sha1.cpp CONTENT "extern const char kImageSha1[] = \"${xbe_sha1}\";\n")
# the build's version for the log: the commit when the project is in git, else unknown
set(BUILD_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_EXECUTABLE)
    execute_process(COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD WORKING_DIRECTORY ${REPO}
                    OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE failed)
    if(NOT failed AND head)
        set(BUILD_COMMIT ${head})
    endif()
endif()
# desktop: the release it was built from, its target and how it updates (update.cpp's notice)
file(STRINGS ${REPO}/VERSION BLACK_VERSION LIMIT_COUNT 1)
# (a VERSION change configures again: a build kept its first version, 2026-12-18)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${REPO}/VERSION)
# BUILD_TARGET picks the desktop one (the Builder passes it): steamframe on linux arm64 by default, else pcvr
if(ANDROID)
    set(BLACK_TARGET "quest")
    set(BLACK_UPDATE_HOW "update from the app")
else()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        set(default_target "steamframe")
    else()
        set(default_target "pcvr")
    endif()
    set(BUILD_TARGET ${default_target} CACHE STRING "the desktop build: pcvr (windows) or steamframe (linux arm64)")
    set_property(CACHE BUILD_TARGET PROPERTY STRINGS pcvr steamframe)
    if(BUILD_TARGET STREQUAL "steamframe")
        set(BLACK_TARGET "steamframe")
        set(BLACK_UPDATE_HOW "restart the launcher to update")
    elseif(BUILD_TARGET STREQUAL "pcvr")
        set(BLACK_TARGET "pcvr")
        set(BLACK_UPDATE_HOW "run BlackXRBuilder.exe to update")
    else()
        message(FATAL_ERROR "BUILD_TARGET is pcvr or steamframe, not '${BUILD_TARGET}'")
    endif()
endif()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/build_info.h CONTENT
     "#define BLACK_COMMIT \"${BUILD_COMMIT}\"\n#define BLACK_VERSION \"${BLACK_VERSION}\"\n#define BLACK_TARGET \"${BLACK_TARGET}\"\n#define BLACK_UPDATE_HOW \"${BLACK_UPDATE_HOW}\"\n")

# dependencies: SDL3 from the checkout Gradle makes (its Java side goes into the APK), the rest fetched
set(SDL_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL)
# (the desktop builds have no Gradle: git clone it here, or failing that download the source archive, no git needed)
set(SDL_TAG release-3.4.16)
if(NOT EXISTS ${SDL_DIR}/CMakeLists.txt)
    file(REMOVE_RECURSE ${SDL_DIR})
    find_package(Git QUIET)
    if(GIT_FOUND)
        message(STATUS "SDL3: cloning ${SDL_TAG}")
        execute_process(COMMAND ${GIT_EXECUTABLE} clone -q --depth 1 --branch ${SDL_TAG}
                                https://github.com/libsdl-org/SDL.git ${SDL_DIR} RESULT_VARIABLE sdl_git)
    endif()
    if(NOT EXISTS ${SDL_DIR}/CMakeLists.txt)
        message(STATUS "SDL3: downloading the ${SDL_TAG} source archive")
        file(REMOVE_RECURSE ${SDL_DIR})
        set(sdl_zip ${CMAKE_CURRENT_BINARY_DIR}/sdl-${SDL_TAG}.zip)
        file(DOWNLOAD https://github.com/libsdl-org/SDL/archive/refs/tags/${SDL_TAG}.zip ${sdl_zip}
             STATUS sdl_dl TLS_VERIFY ON)
        list(GET sdl_dl 0 sdl_dl_code)
        if(sdl_dl_code EQUAL 0)
            file(ARCHIVE_EXTRACT INPUT ${sdl_zip} DESTINATION ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
            file(RENAME ${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL-${SDL_TAG} ${SDL_DIR})
            file(REMOVE ${sdl_zip})
        endif()
    endif()
    if(NOT EXISTS ${SDL_DIR}/CMakeLists.txt)
        message(FATAL_ERROR "SDL3 is missing from ${SDL_DIR} and couldn't be fetched (git or download): clone "
                            "https://github.com/libsdl-org/SDL (tag ${SDL_TAG}) there by hand")
    endif()
endif()
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
add_subdirectory(${SDL_DIR} ${CMAKE_CURRENT_BINARY_DIR}/SDL EXCLUDE_FROM_ALL)

set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL ON CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_SPVREMAPPER OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(glslang GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git GIT_TAG 16.0.0 GIT_SHALLOW TRUE)
FetchContent_Declare(tomlplusplus GIT_REPOSITORY https://github.com/marzer/tomlplusplus.git GIT_TAG v3.4.0 GIT_SHALLOW TRUE)
FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui.git GIT_TAG v1.91.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(glslang tomlplusplus imgui)

# the SDK's runtime but its Windows parts, and those the game replaces (src/sound, src/d3d)
file(GLOB RUNTIME_SOURCES ${SDK}/runtime/*/*.cpp)
list(FILTER RUNTIME_SOURCES EXCLUDE REGEX
     "/runtime/app/|/core/input\\.cpp$|/gpu/(d3d12|render_thread)\\.cpp$|/audio/xaudio2\\.cpp$|/xdk/(dsound|d3d8)\\.cpp$")
# the game's sources: its hooks, sound, Direct3D 8 and settings
file(GLOB GAME_HOST_SOURCES CONFIGURE_DEPENDS ${GAME}/*/*.cpp)
file(GLOB ANDROID_SOURCES CONFIGURE_DEPENDS ${NATIVE}/*.cpp)
set(IMGUI_SOURCES ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)

# the vr buttstocks' meshes (vr_gun.cpp): generated by tools/stocks.py at build time, 4 MB of tables kept out of git
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(VR_STOCKS ${CMAKE_CURRENT_BINARY_DIR}/game/vr_stocks.h)
add_custom_command(OUTPUT ${VR_STOCKS} ${CMAKE_CURRENT_BINARY_DIR}/game/vr_world_stock.h
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/stocks.py --out ${VR_STOCKS}
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/stocks.py ${CMAKE_CURRENT_SOURCE_DIR}/tools/m249stock.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/tools/g36stock.py
                   COMMENT "Generating the vr stocks' meshes")
# the shooting range's meshes (range_objects.cpp, native/range_draw.inc)
set(RANGE_MODELS ${CMAKE_CURRENT_BINARY_DIR}/game/range_models.h)
add_custom_command(OUTPUT ${RANGE_MODELS}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/range_models.py --out ${RANGE_MODELS}
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tools/range_models.py
                   COMMENT "Generating the shooting range's meshes")
# TOTEST.md built in: the in-game test checklist (vr_totest.cpp) reads it
set(VR_TOTEST ${CMAKE_CURRENT_BINARY_DIR}/game/vr_totest_md.h)
add_custom_command(OUTPUT ${VR_TOTEST}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/TOTEST.md ${VR_TOTEST} kTotestMd
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/TOTEST.md ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed.py
                   COMMENT "Embedding TOTEST.md")

# the clips of distant gunfire (src/game/audible.cpp), assets_audio/distant_shots.bin made by tools/make_distant_shots.py
set(ROOM_ASSETS ${CMAKE_CURRENT_BINARY_DIR}/game/room_assets.h)
file(GLOB ROOM_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_room/*)
add_custom_command(OUTPUT ${ROOM_ASSETS}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_room.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_room ${ROOM_ASSETS}
                   DEPENDS ${ROOM_FILES} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_room.py
                   COMMENT "the interrogation room's meshes and textures")
set(DISTANT_SHOTS ${CMAKE_CURRENT_BINARY_DIR}/game/distant_shots.h)
add_custom_command(OUTPUT ${DISTANT_SHOTS}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/distant_shots.bin ${DISTANT_SHOTS} kDistantShots
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/distant_shots.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the distant gunfire clips")
# a bullet on the shooting range's steel (src/game/range_objects.cpp), assets_audio/metal_hits.bin made by tools/make_metal_hits.py
set(METAL_HITS ${CMAKE_CURRENT_BINARY_DIR}/game/metal_hits.h)
add_custom_command(OUTPUT ${METAL_HITS}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/metal_hits.bin ${METAL_HITS} kMetalHits
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/metal_hits.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the steel targets' clips")

# a buff card eaten (src/game/vr_cards.cpp), assets_audio/card_eat.bin made by tools/make_card_eat.py
set(CARD_EAT ${CMAKE_CURRENT_BINARY_DIR}/game/card_eat.h)
add_custom_command(OUTPUT ${CARD_EAT}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/card_eat.bin ${CARD_EAT} kCardEat
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/card_eat.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the eaten card's sound")
# and one taken out of the pouch
set(CARD_TAKE ${CMAKE_CURRENT_BINARY_DIR}/game/card_take.h)
add_custom_command(OUTPUT ${CARD_TAKE}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/card_take.bin ${CARD_TAKE} kCardTake
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/card_take.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the taken card's sound")
# and its flap lifted
set(FLAP_LIFT ${CMAKE_CURRENT_BINARY_DIR}/game/flap_lift.h)
add_custom_command(OUTPUT ${FLAP_LIFT}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/flap_lift.bin ${FLAP_LIFT} kFlapLift
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/flap_lift.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the lifted flap's sound")

# onslaught's weapon box (src/game/vr_magsound.cpp): a hand on it, its lid's creak, squeak and slam
set(BOX_SOUNDS)
foreach(clip touch:Touch creak:Creak squeak:Squeak slam:Slam)
    string(REPLACE ":" ";" clip ${clip})
    list(GET clip 0 file)
    list(GET clip 1 name)
    set(header ${CMAKE_CURRENT_BINARY_DIR}/game/box_${file}.h)
    set(bin ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/box_${file}.bin)
    add_custom_command(OUTPUT ${header}
                       COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py ${bin} ${header} kBox${name}
                       DEPENDS ${bin} ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                       COMMENT "Embedding the weapon box's sound: ${file}")
    list(APPEND BOX_SOUNDS ${header})
endforeach()
# and a wave starting
set(WAVE_START ${CMAKE_CURRENT_BINARY_DIR}/game/wave_start.h)
add_custom_command(OUTPUT ${WAVE_START}
                   COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                           ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/wave_start.bin ${WAVE_START} kWaveStart
                   DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/assets_audio/wave_start.bin ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_bin.py
                   COMMENT "Embedding the wave's sound")

# on-device: the same sources and settings as a static library, main_host, in place of libmain.so
set(HOST_LIST ${RUNTIME_SOURCES} ${GAME_HOST_SOURCES} ${ANDROID_SOURCES} ${GEN_SOURCES} ${IMGUI_SOURCES}
    ${CMAKE_CURRENT_BINARY_DIR}/image_sha1.cpp ${VR_STOCKS} ${RANGE_MODELS} ${VR_TOTEST} ${DISTANT_SHOTS} ${METAL_HITS} ${CARD_EAT} ${CARD_TAKE} ${FLAP_LIFT} ${BOX_SOUNDS} ${WAVE_START} ${ROOM_ASSETS})
if(BLACKQUEST_ONDEVICE)
    set(HOST_TARGET main_host)
    add_library(${HOST_TARGET} STATIC ${HOST_LIST})
elseif(ANDROID)
    set(HOST_TARGET main)
    add_library(${HOST_TARGET} SHARED ${HOST_LIST})
else()
    # pcvr / steam frame: an executable, the game's files found beside it or through BLACK_ISO
    set(HOST_TARGET BlackXR)
    add_executable(${HOST_TARGET} ${HOST_LIST})
endif()
# compat/ for the SDK's x86 header, the SDK harness's for the Winsock and DXGI names its portable runtime uses
# (not on windows: their x86intrin.h and windows.h stubs would shadow clang's and the sdk's real ones)
if(NOT WIN32)
    target_include_directories(${HOST_TARGET} PRIVATE ${NATIVE}/compat ${SDK}/harness/compat)
else()
    # windows: strings.h, unistd.h and the bsd socket names the host sources take from posix
    target_include_directories(${HOST_TARGET} PRIVATE ${NATIVE}/compat_win32)
endif()
target_include_directories(${HOST_TARGET} PRIVATE ${NATIVE} ${GAME} ${SDK}/runtime ${GEN}
                           ${CMAKE_CURRENT_BINARY_DIR} ${glslang_SOURCE_DIR})
target_include_directories(${HOST_TARGET} SYSTEM PRIVATE ${imgui_SOURCE_DIR})
# x86 chars are signed, as the game's code and the runtime were written for
target_compile_options(${HOST_TARGET} PRIVATE -fno-strict-aliasing -fsigned-char)
set(HOST_SOURCES ${RUNTIME_SOURCES} ${GAME_HOST_SOURCES} ${ANDROID_SOURCES})
set_source_files_properties(${HOST_SOURCES} PROPERTIES COMPILE_OPTIONS "-include;${NATIVE}/compat/crt.h")
set_source_files_properties(${GEN_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-O2;-w;-fno-strict-aliasing;-fsigned-char")
set_source_files_properties(${NATIVE}/vk_shader.cpp PROPERTIES COMPILE_DEFINITIONS ENABLE_HLSL)
# blackquest: the PAL → US xbe patch holds bytes of the game, so it is never in our repo. It comes from
# black-android at the commit we're based on, checked by its sha256: the ref/ checkout, else a download. Without it
# the build still works and only the US disc is accepted (game_files.cpp: an empty patch converts nothing)
set(EUROPE_PATCH_SHA256 3cb0f57bb9a8ee6e01e4654bafb331efa82946c5665b87428464fb1c1c19c390)
set(EUROPE_PATCH ${CMAKE_CURRENT_BINARY_DIR}/europe.patch)
if(NOT EXISTS ${EUROPE_PATCH})
    set(europe_ref ${REPO}/ref/black-android/src/common/europe.patch)
    if(EXISTS ${europe_ref})
        file(SHA256 ${europe_ref} europe_sha)
        if(europe_sha STREQUAL EUROPE_PATCH_SHA256)
            file(COPY_FILE ${europe_ref} ${EUROPE_PATCH})
        endif()
    endif()
endif()
if(NOT EXISTS ${EUROPE_PATCH})
    file(DOWNLOAD https://raw.githubusercontent.com/ranggacasper/black-android/8e9c6fc7d570503ea68d039cff16c09339ee6d30/src/common/europe.patch
         ${EUROPE_PATCH}.part EXPECTED_HASH SHA256=${EUROPE_PATCH_SHA256} STATUS europe_status)
    list(GET europe_status 0 europe_code)
    if(europe_code EQUAL 0)
        file(RENAME ${EUROPE_PATCH}.part ${EUROPE_PATCH})
    else()
        file(REMOVE ${EUROPE_PATCH}.part)
        message(WARNING "europe.patch not fetched (${europe_status}): this build takes the US disc only")
        file(WRITE ${EUROPE_PATCH} "")
    endif()
endif()
set_source_files_properties(${NATIVE}/game_files.cpp PROPERTIES
    COMPILE_DEFINITIONS "EUROPE_PATCH=\"${EUROPE_PATCH}\""
    OBJECT_DEPENDS ${EUROPE_PATCH})
target_link_libraries(${HOST_TARGET} PRIVATE SDL3::SDL3 tomlplusplus::tomlplusplus glslang glslang-default-resource-limits)
if(ANDROID)
    # blackquest: the openxr loader from the khronos aar (gradle prefab)
    find_package(OpenXR REQUIRED CONFIG)
    target_link_libraries(${HOST_TARGET} PRIVATE vulkan android log z OpenXR::openxr_loader)
    # 16 KB pages, as Android 15 devices may have
    target_link_options(${HOST_TARGET} PRIVATE -Wl,-z,max-page-size=16384)
else()
    # desktop: the khronos sdk's config (OpenXR_DIR), else pkg-config's openxr, else a bare openxr_loader
    find_package(Vulkan REQUIRED)
    find_package(OpenXR CONFIG QUIET)
    if(TARGET OpenXR::openxr_loader)
        target_link_libraries(${HOST_TARGET} PRIVATE OpenXR::openxr_loader)
    else()
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(OPENXR IMPORTED_TARGET openxr)
        endif()
        if(TARGET PkgConfig::OPENXR)
            target_link_libraries(${HOST_TARGET} PRIVATE PkgConfig::OPENXR)
        else()
            find_path(OPENXR_INCLUDE openxr/openxr.h REQUIRED)
            find_library(OPENXR_LOADER NAMES openxr_loader REQUIRED)
            target_include_directories(${HOST_TARGET} PRIVATE ${OPENXR_INCLUDE})
            target_link_libraries(${HOST_TARGET} PRIVATE ${OPENXR_LOADER})
        endif()
    endif()
    target_link_libraries(${HOST_TARGET} PRIVATE Vulkan::Vulkan)
    if(UNIX)
        find_package(ZLIB REQUIRED)
        target_link_libraries(${HOST_TARGET} PRIVATE ZLIB::ZLIB dl pthread)
    endif()
    if(WIN32)
        # windows: zlib built here (no system one), winsock and the adapter list for co-op
        set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git GIT_TAG v1.3.1 GIT_SHALLOW TRUE
                             EXCLUDE_FROM_ALL)
        FetchContent_MakeAvailable(zlib)
        # (vulkan.cpp alone includes zlib.h: kept off the other sources, the recompiled partitions above all)
        set_property(SOURCE ${NATIVE}/vulkan.cpp APPEND PROPERTY INCLUDE_DIRECTORIES ${zlib_SOURCE_DIR} ${zlib_BINARY_DIR})
        target_link_libraries(${HOST_TARGET} PRIVATE zlibstatic ws2_32 iphlpapi)
    endif()
    # sdl's dll / .so beside the exe
    add_custom_command(TARGET ${HOST_TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:${HOST_TARGET}>)
endif()

# on-device: the apk's own shared libraries (SDL3, the openxr loader and, with them, libc++_shared) come in by a stub
# linking them; the kit the headset links libmain.so from (ondevice/stage_game.py takes it): the host archive and
# glslang's with their debug info stripped (the apk's libmain.so is stripped anyway), image_symbols.h to check the
# headset's recompile against, and europe.patch for a Europe xbe
if(BLACKQUEST_ONDEVICE)
    set_target_properties(main_host PROPERTIES POSITION_INDEPENDENT_CODE ON)
    add_library(blackquest_deps SHARED ${REPO}/ondevice/host/deps_stub.c)
    target_link_libraries(blackquest_deps PRIVATE SDL3::SDL3 OpenXR::openxr_loader)
    target_link_options(blackquest_deps PRIVATE -Wl,-z,max-page-size=16384)
    add_dependencies(blackquest_deps main_host glslang glslang-default-resource-limits)
    # relinked when the archives change: the kit is copied after its link, and the stub alone never changes
    set_target_properties(blackquest_deps PROPERTIES LINK_DEPENDS
        "$<TARGET_FILE:main_host>;$<TARGET_FILE:glslang>;$<TARGET_FILE:glslang-default-resource-limits>")
    # the launcher of the build's tools (ondevice/game/cpp/spawn.cpp: exit status and peak memory from wait4)
    add_library(blackquest_spawn SHARED ${REPO}/ondevice/game/cpp/spawn.cpp)
    target_link_options(blackquest_spawn PRIVATE -Wl,-z,max-page-size=16384)
    add_custom_command(TARGET blackquest_deps POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory ${BLACKQUEST_HOSTKIT_DIR}
        COMMAND ${CMAKE_OBJCOPY} --strip-debug $<TARGET_FILE:main_host> ${BLACKQUEST_HOSTKIT_DIR}/libblackhost.a
        COMMAND ${CMAKE_OBJCOPY} --strip-debug $<TARGET_FILE:glslang> ${BLACKQUEST_HOSTKIT_DIR}/libglslang.a
        COMMAND ${CMAKE_OBJCOPY} --strip-debug $<TARGET_FILE:glslang-default-resource-limits>
                ${BLACKQUEST_HOSTKIT_DIR}/libglslang-default-resource-limits.a
        COMMAND ${CMAKE_COMMAND} -E copy ${GEN}/image_symbols.h ${BLACKQUEST_HOSTKIT_DIR}/image_symbols.h
        COMMAND ${CMAKE_COMMAND} -E copy ${EUROPE_PATCH} ${BLACKQUEST_HOSTKIT_DIR}/europe.patch
        VERBATIM)
endif()
