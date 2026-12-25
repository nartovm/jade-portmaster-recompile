set(RESOT_ROOT "${LOCAL}/${SANDS_STAGE}")
set(RT "${RESOT_ROOT}/port/third_party/xboxrecomp/src")
set(TARGET_DIR "${RESOT_ROOT}/source/xbox-retail")
set(ANDROID_HOST "${RESOT_ROOT}/port/android")
include("${RESOT_ROOT}/runtime.cmake")
add_executable(sands linux.c ${RUNTIME_SOURCES}
    "${TARGET_DIR}/target_hooks.c"
    "${ANDROID_HOST}/src/main_android.c"
    "${ANDROID_HOST}/src/input_android.c"
    "${ANDROID_HOST}/src/audio_android.c"
    "${ANDROID_HOST}/src/options_android.c"
    "${ANDROID_HOST}/src/host_files.c"
    "${ANDROID_HOST}/src/sha256.c"
    "${RESOT_ROOT}/port/windows/src/scene.c"
    "${RESOT_ROOT}/port/game/recomp_manual.c"
    "${RESOT_ROOT}/port/game/resot_menu_pointer.c"
    $<TARGET_OBJECTS:lifted>)
sands_config(sands)
add_dependencies(sands resot_native_shaders)
add_library(sands_shader_compiler STATIC shader_compiler.cpp)
target_compile_features(sands_shader_compiler PRIVATE cxx_std_17)
target_include_directories(sands_shader_compiler PUBLIC "${LOCAL}/deps/upstream/port/render")
target_include_directories(sands_shader_compiler PRIVATE "${LOCAL}/deps/upstream/build/deps/glslang")
target_link_libraries(sands_shader_compiler PRIVATE glslang glslang-default-resource-limits SPIRV-Tools-opt)
target_link_libraries(sands PRIVATE "${LOCAL}/deps/sdl-build/libSDL3.so.0" sands_shader_compiler m pthread dl)
if(SANDS_PGO STREQUAL "generate")
    # Ubuntu's arm64 libclang-rt-21-dev, unpacked by toolchain/pgo.sh.
    target_link_libraries(sands PRIVATE -Wl,-u,__llvm_profile_runtime
        "${LOCAL}/deps/pgo/rt/usr/lib/llvm-21/lib/clang/21/lib/linux/libclang_rt.profile-aarch64.a")
endif()
# Our own first instructions instead of the start files of glibc and GCC.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    enable_language(ASM)
    set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/start.S" PROPERTIES
        COMPILE_OPTIONS "--target=${CMAKE_C_COMPILER_TARGET}")
    target_sources(sands PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/start.S")
    target_link_options(sands PRIVATE -nostartfiles)
endif()
set_target_properties(sands PROPERTIES BUILD_WITH_INSTALL_RPATH YES INSTALL_RPATH "$ORIGIN" LINKER_LANGUAGE CXX)
