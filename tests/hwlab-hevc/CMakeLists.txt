cmake_minimum_required(VERSION 3.22)
# NEXT2 §2 Hardware Lab, HEVC on a base PS4 (VHEV00001): tests/hwdec-suite-1's core engine (journal, quarantine,
# whole-picture SHA-256 checks against PC references, native breadcrumbs), patched by patch_suite.py into the build
# folder (suite 1 itself is never changed). V7's package profile (cmake add_self / add_pkg defaults).
project(v7hwlab C CXX)
if(NOT PS4)
    message(FATAL_ERROR "Use cmake/ps4-linux.cmake")
endif()
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(SUITE "${REPO_ROOT}/tests/hwdec-suite-1")
set(LAB_SRC "${CMAKE_BINARY_DIR}/lab-src")
# NATIVE cycle: HWLAB_SHEVC builds VHEV00003 (patch_suite.py 9-10: libSceVdecShevc + HEVC entry points, category gd).
# VHEV00002 was the same without heap_ps4.c: it died in its first malloc.
option(HWLAB_SHEVC "VHEV00003: HEVC stream layer preloaded, category gd" OFF)
if (HWLAB_SHEVC)
    set(_shevc 1)
else ()
    set(_shevc 0)
endif ()
execute_process(COMMAND "${CMAKE_COMMAND}" -E env "HWLAB_SHEVC=${_shevc}" python3 -I "${CMAKE_CURRENT_LIST_DIR}/patch_suite.py" "${SUITE}" "${LAB_SRC}" COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND python3 -I "${LAB_SRC}/fingerprint.py" OUTPUT_VARIABLE SUITE_ENGINE_ID OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/patch_suite.py"
             "${SUITE}/main.c" "${SUITE}/runner.inc" "${SUITE}/runtime.inc" "${SUITE}/jobs.h" "${SUITE}/dataset.h"
             "${CMAKE_CURRENT_LIST_DIR}/assets/small_assets.json")
if (HWLAB_SHEVC)
    set(HWDIAG_TITLE_ID VHEV00003)
else ()
    set(HWDIAG_TITLE_ID VHEV00001)
endif ()
# NEXT4 §2: headless (ui_headless.c instead of suite 1's SDL/Piglet ui.c), no history export at start
add_executable(v7hwdiag "${LAB_SRC}/main.c" "${LAB_SRC}/abi_check.cpp" "${LAB_SRC}/journal.c"
               "${CMAKE_CURRENT_LIST_DIR}/ui_headless.c" "${LAB_SRC}/cpu_transfer.c")
if (HWLAB_SHEVC)
    target_sources(v7hwdiag PRIVATE "${REPO_ROOT}/src/native/heap_ps4.c")
endif ()
# the suite's "../hwdec-standalone/..." includes resolve from the original folder
target_include_directories(v7hwdiag PRIVATE "${LAB_SRC}" "${SUITE}")
target_compile_definitions(v7hwdiag PRIVATE SUITE_ENGINE_ID="${SUITE_ENGINE_ID}" HWDIAG_TITLE_ID="${HWDIAG_TITLE_ID}"
                           HWDIAG_EXPORT_AT_START=0)
target_compile_options(v7hwdiag PRIVATE -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter)
target_link_options(v7hwdiag PRIVATE "-Map=${CMAKE_BINARY_DIR}/v7hwdiag.map")
target_link_libraries(v7hwdiag SceSysmodule SceSystemService mbedcrypto)

set(PKG_ROMFS "${CMAKE_BINARY_DIR}/pkg_romfs")
file(MAKE_DIRECTORY "${PKG_ROMFS}/sce_sys/about" "${PKG_ROMFS}/sce_module" "${PKG_ROMFS}/assets")
foreach(f libc.prx libSceFios2.prx)
    configure_file("${REPO_ROOT}/external/pplay-reference/data/ps4/romfs/sce_module/${f}" "${PKG_ROMFS}/sce_module/${f}" COPYONLY)
endforeach()
configure_file("${REPO_ROOT}/external/pplay-reference/data/ps4/romfs/sce_sys/about/right.sprx" "${PKG_ROMFS}/sce_sys/about/right.sprx" COPYONLY)
configure_file("${REPO_ROOT}/assets/icon0.png" "${PKG_ROMFS}/sce_sys/icon0.png" COPYONLY)
configure_file(README.txt "${PKG_ROMFS}/README.txt" COPYONLY)
configure_file("${SUITE}/NOTICE.txt" "${PKG_ROMFS}/NOTICE.txt" COPYONLY)
configure_file("${SUITE}/APACHE-2.0.txt" "${PKG_ROMFS}/APACHE-2.0.txt" COPYONLY)
configure_file("${REPO_ROOT}/LICENSE" "${PKG_ROMFS}/LICENSE.txt" COPYONLY)
# the fixtures the lab's jobs use: the H.264 control film, the HEVC Main films (NEXT4: and the small 360p / 720p ones)
# and the licences; headless (NEXT4): no font, no shaders
foreach(f movie24.h264 hevc_1080p24_main.hevc hevc_1440p24_main.hevc hevc_2160p24_main.hevc manifest.json
          FONT-LICENSE.txt MOONLIGHT-DX-LICENSE.txt OPENGNM-LICENSE.txt)
    configure_file("${SUITE}/assets/${f}" "${PKG_ROMFS}/assets/${f}" COPYONLY)
endforeach()
foreach(f hevc_360p24_main.hevc hevc_720p24_main.hevc small_assets.json)
    configure_file("${CMAKE_CURRENT_LIST_DIR}/assets/${f}" "${PKG_ROMFS}/assets/${f}" COPYONLY)
endforeach()
add_self(v7hwdiag)
if (HWLAB_SHEVC)
    add_pkg(v7hwdiag "${PKG_ROMFS}" "${HWDIAG_TITLE_ID}" "V7 Lab HEVC Shevc gd" "01.00" 0 gd)
else ()
    add_pkg(v7hwdiag "${PKG_ROMFS}" "${HWDIAG_TITLE_ID}" "V7 Lab HEVC on base PS4" "01.01")
endif ()
