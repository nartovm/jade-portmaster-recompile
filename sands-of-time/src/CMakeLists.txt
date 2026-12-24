cmake_minimum_required(VERSION 3.22)
project(sands C CXX)
set(SANDS_STAGE "linux-src" CACHE STRING "Staging directory under local/ (prepare.py)")
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
get_filename_component(LOCAL "${CMAKE_CURRENT_SOURCE_DIR}/../local" ABSOLUTE)
set(RESOT_ROOT "${LOCAL}/deps/upstream")
set(RT "${RESOT_ROOT}/port/third_party/xboxrecomp/src")
set(RESOT_DXC "${LOCAL}/deps/dxc/bin/dxc")
set(RESOT_PYTHON "/usr/bin/python3")
add_subdirectory("${RESOT_ROOT}/port/render" shader-compiler)
set(native_shaders "${CMAKE_BINARY_DIR}/native-shaders")
add_custom_command(OUTPUT "${native_shaders}/nv2a_native_shaders.h"
    COMMAND "${RESOT_PYTHON}" "${LOCAL}/${SANDS_STAGE}/tools/build-native-shaders.py"
            --dxc "${RESOT_DXC}" --output "${native_shaders}"
    DEPENDS "${LOCAL}/${SANDS_STAGE}/tools/build-native-shaders.py"
            "${LOCAL}/${SANDS_STAGE}/tools/native-vertex-source.py"
            "${LOCAL}/${SANDS_STAGE}/tools/check-hlsl.py"
            "${LOCAL}/${SANDS_STAGE}/tools/psflags.py"
            "${RT}/kernel/nv2a_hw_d3d11.inc" VERBATIM)
add_custom_target(resot_native_shaders DEPENDS "${native_shaders}/nv2a_native_shaders.h")
include(linux.cmake)
