# the room codes' add-on (blackxr_eos.cpp): built apart from the game, by the maintainer, once per target, with the
# epic online services sdk (not redistributable: never in git or the source zip) and the product's ids
# (coop-online.toml at the repo's root, git-ignored). the game loads what this makes at run time (coop_online.cpp).
#   EOS_SDK          the sdk's SDK folder (Include, Lib, Bin)
#   EOS_ANDROID_SDK  android: the android sdk's SDK folder (Include/Android), EOS_ANDROID_LIB its libEOSSDK.so (the aar's)
#   BXE_IDS          the ids' toml (default ../coop-online.toml)
cmake_minimum_required(VERSION 3.20)
project(blackxr_eos CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(BXE_IDS "${CMAKE_CURRENT_SOURCE_DIR}/../coop-online.toml" CACHE FILEPATH "the epic ids")
if(NOT EXISTS "${BXE_IDS}")
    message(FATAL_ERROR "no ${BXE_IDS}: the epic product's ids (see NOTES, room codes)")
endif()
file(STRINGS "${BXE_IDS}" ids)
foreach(key product_id sandbox_id deployment_id client_id client_secret)
    set(${key} "")
    foreach(line IN LISTS ids)
        if(line MATCHES "^[ \t]*${key}[ \t]*=[ \t]*\"([^\"]*)\"")
            set(${key} "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(${key} STREQUAL "")
        message(FATAL_ERROR "${BXE_IDS} has no ${key}")
    endif()
endforeach()
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/bxe_credentials.h" CONTENT
"#pragma once
namespace bxe {
constexpr const char* kProduct = \"${product_id}\";
constexpr const char* kSandbox = \"${sandbox_id}\";
constexpr const char* kDeployment = \"${deployment_id}\";
constexpr const char* kClient = \"${client_id}\";
constexpr const char* kSecret = \"${client_secret}\";
}
")

if(NOT EOS_SDK)
    message(FATAL_ERROR "set EOS_SDK to the epic online services sdk's SDK folder")
endif()
add_library(blackxr_eos SHARED blackxr_eos.cpp)
target_include_directories(blackxr_eos PRIVATE "${EOS_SDK}/Include" "${CMAKE_CURRENT_BINARY_DIR}"
                           "${CMAKE_CURRENT_SOURCE_DIR}/../src/game")
set_target_properties(blackxr_eos PROPERTIES CXX_VISIBILITY_PRESET hidden PREFIX "lib")
if(WIN32)
    set_target_properties(blackxr_eos PROPERTIES PREFIX "")
    target_link_libraries(blackxr_eos PRIVATE "${EOS_SDK}/Lib/EOSSDK-Win64-Shipping.lib")
elseif(ANDROID)
    target_include_directories(blackxr_eos PRIVATE "${EOS_ANDROID_SDK}/Include")
    target_link_libraries(blackxr_eos PRIVATE "${EOS_ANDROID_LIB}" log)
    target_link_options(blackxr_eos PRIVATE -Wl,-z,max-page-size=16384)
else()
    # linux arm64 (the steam frame): the sdk's library beside this one
    target_link_libraries(blackxr_eos PRIVATE "${EOS_SDK}/Bin/libEOSSDK-LinuxArm64-Shipping.so")
    set_target_properties(blackxr_eos PROPERTIES BUILD_RPATH "\$ORIGIN" INSTALL_RPATH "\$ORIGIN")
endif()
