cmake_minimum_required(VERSION 3.22)
# NEXT3 §4 HDR diagnostic (scripts/build-hwlab-hdr.sh): V7's package profile (PAID 0x3800000000000035 + authinfo,
# category gde, as VGPU00001, which installs and runs on the owner's console), two variants:
#   HDR  VHDR00001: param.sfo ATTRIBUTE 0x20000000 (bit 29 "supports HDR" in the shadPS4 emulator's model)
#   SDR  VHDR00002: ATTRIBUTE 0 (only needed when VHDR00001's PQ request is refused)
project(v7hdr C)
if(NOT PS4)
    message(FATAL_ERROR "Use cmake/ps4-linux.cmake")
endif()
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(LAB_VARIANT "HDR" CACHE STRING "HDR or SDR")
set(V7_AUTH_INFO "000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000")
if(LAB_VARIANT STREQUAL "HDR")
    set(LAB_TITLE_ID VHDR00001)
    set(LAB_ATTRIBUTE 536870912)   # 0x20000000
    set(LAB_PROFILE "package ATTRIBUTE 0x20000000 (HDR bit)")
elseif(LAB_VARIANT STREQUAL "SDR")
    set(LAB_TITLE_ID VHDR00002)
    set(LAB_ATTRIBUTE 0)
    set(LAB_PROFILE "package ATTRIBUTE 0 (no HDR bit)")
else()
    message(FATAL_ERROR "LAB_VARIANT must be HDR or SDR")
endif()
set(CMAKE_C_STANDARD 11)
add_executable(v7hdr main.c)
target_compile_options(v7hdr PRIVATE -O2 -g -Wall -Wextra -Werror -Wno-unused-parameter)
target_compile_definitions(v7hdr PRIVATE LAB_TITLE_ID="${LAB_TITLE_ID}" LAB_PROFILE="${LAB_PROFILE}")
target_link_options(v7hdr PRIVATE "-Map=${CMAKE_BINARY_DIR}/v7hdr.map")
target_link_libraries(v7hdr SceVideoOut SceSystemService)

set(PKG_ROMFS "${CMAKE_BINARY_DIR}/pkg_romfs")
file(MAKE_DIRECTORY "${PKG_ROMFS}/sce_sys/about" "${PKG_ROMFS}/sce_module")
foreach(f libc.prx libSceFios2.prx)
    configure_file("${REPO_ROOT}/external/pplay-reference/data/ps4/romfs/sce_module/${f}" "${PKG_ROMFS}/sce_module/${f}" COPYONLY)
endforeach()
configure_file("${REPO_ROOT}/external/pplay-reference/data/ps4/romfs/sce_sys/about/right.sprx" "${PKG_ROMFS}/sce_sys/about/right.sprx" COPYONLY)
configure_file("${REPO_ROOT}/assets/icon0.png" "${PKG_ROMFS}/sce_sys/icon0.png" COPYONLY)
configure_file(README.txt "${PKG_ROMFS}/README.txt" COPYONLY)
configure_file("${REPO_ROOT}/LICENSE" "${PKG_ROMFS}/LICENSE.txt" COPYONLY)

set_property(TARGET v7hdr APPEND PROPERTY LINK_DEPENDS "${PS4_LINK_SCRIPT}")
add_custom_command(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin" "${CMAKE_CURRENT_BINARY_DIR}/v7hdr.oelf"
        COMMAND ${CMAKE_COMMAND} -E env "OO_PS4_TOOLCHAIN=${OPENORBIS}" "${PS4_HOST_BIN}/create-fself" "-in=v7hdr"
                "-out=v7hdr.oelf" "--eboot" "eboot.bin" "--paid" "0x3800000000000035" "--authinfo" "${V7_AUTH_INFO}"
        VERBATIM
        DEPENDS v7hdr "${PS4_HOST_BIN}/create-fself")
add_custom_target(v7hdr_self ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/eboot.bin")
add_pkg(v7hdr "${PKG_ROMFS}" "${LAB_TITLE_ID}" "V7 HDR diagnostic ${LAB_VARIANT}" "01.00" ${LAB_ATTRIBUTE} "gde")
