# prepare.py stages the lift here: hard links, plus the files it changes.
set(GEN "${LOCAL}/${SANDS_STAGE}/gen")
set(TARGET_DIR "${RESOT_ROOT}/source/xbox-retail")
set(ANDROID_HOST "${RESOT_ROOT}/port/android")
set(SDL_SRC "${LOCAL}/deps/SDL3-3.4.18")
file(GLOB_RECURSE LIFTED CONFIGURE_DEPENDS "${GEN}/*.c")
if(NOT LIFTED)
    message(FATAL_ERROR "Run toolchain/lift.sh first")
endif()
function(sands_config name)
    target_compile_definitions(${name} PRIVATE RESOT_RUNTIME_RETAIL=1 RESOT_LINUX=1 _GNU_SOURCE "RESOT_DEFAULT_ASPECT=\"4:3\"")
    target_include_directories(${name} PRIVATE
        "${ANDROID_HOST}/compat" "${TARGET_DIR}" "${GEN}"
        "${RT}" "${RT}/kernel" "${RT}/platform" "${RT}/apu" "${RT}/nv2a" "${RT}/usb"
        "${RT}/input" "${RT}/audio" "${RT}/video" "${RT}/d3d"
        "${RESOT_ROOT}/port/third_party/xboxrecomp/include/xbox"
        "${native_shaders}" "${SDL_SRC}/include" "${RESOT_ROOT}/port/render")
    target_compile_options(${name} PRIVATE -fwrapv -fsigned-char -ffp-contract=off -fno-strict-aliasing
        -O2 -ffunction-sections -fdata-sections)
    # Atomics in place: Cortex-A35 has no LSE, for which the library's
    # out-of-line versions look every time.
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        target_compile_options(${name} PRIVATE -mno-outline-atomics)
    endif()
    # Profile-guided optimisation: SANDS_PGO=generate builds counters into the
    # game and runtime, SANDS_PGO=use reads SANDS_PGO_DATA (llvm-profdata merge).
    if(SANDS_PGO STREQUAL "generate")
        target_compile_options(${name} PRIVATE -fprofile-generate)
    elseif(SANDS_PGO STREQUAL "use")
        target_compile_options(${name} PRIVATE "-fprofile-use=${SANDS_PGO_DATA}")
    endif()
    # No warnings about lifted code but one: a function that changed since the
    # profile was taken loses it, is laid out as cold code and runs slower.
    if(SANDS_PGO STREQUAL "use")
        target_compile_options(${name} PRIVATE -Wno-everything -Wbackend-plugin "SHELL:-mllvm -pgo-warn-missing-function")
    else()
        target_compile_options(${name} PRIVATE -w)
    endif()
    # A static function goes into the profile by its file's name alone, not by
    # the folder of this copy: sands.profdata.xz serves a build anywhere.
    if(SANDS_PGO)
        target_compile_options(${name} PRIVATE "SHELL:-mllvm -static-func-full-module-prefix=false")
    endif()
endfunction()
list(REMOVE_ITEM LIFTED "${GEN}/xdk/xapi/xapi_0000.c" "${GEN}/xdk/d3d8/d3d8_0000.c")
list(APPEND LIFTED "${LOCAL}/${SANDS_STAGE}/xapi_0000.c" "${LOCAL}/${SANDS_STAGE}/d3d8_0000.c")
set_source_files_properties("${LOCAL}/${SANDS_STAGE}/d3d8_0000.c" PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}")
# Hand-written replacements of lifted routines, when prepare.py staged any.
file(GLOB NATIVE CONFIGURE_DEPENDS "${GEN}/native/*.c")
if(NATIVE)
    set_source_files_properties(${NATIVE} PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/native;${CMAKE_CURRENT_SOURCE_DIR}")
endif()
add_library(lifted OBJECT ${LIFTED})
sands_config(lifted)
include(host.cmake)

# One host address for the fields of a guest object (guest_addr.cpp): a plugin
# of the cross compiler, for every lifted file and after the FP pass below.
option(SANDS_GUEST_ADDR "Share the addresses of guest objects" ON)
set(addr_pass "")
if(SANDS_GUEST_ADDR)
    if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_C_COMPILER_VERSION MATCHES "^21[.]")
        message(FATAL_ERROR "The address pass needs Clang 21. Configure with -DSANDS_GUEST_ADDR=OFF to disable it.")
    endif()
    set(addr_pass "${CMAKE_BINARY_DIR}/guest_addr.so")
    add_custom_command(OUTPUT "${addr_pass}"
        COMMAND "${RESOT_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/guest_addr.py" "${addr_pass}"
        DEPENDS guest_addr.py guest_addr.cpp VERBATIM)
    set_source_files_properties(${LIFTED} PROPERTIES
        OBJECT_DEPENDS "${addr_pass}" COMPILE_OPTIONS "-fpass-plugin=${addr_pass}")
    # The pass gives each lifted routine a second entry (FastEntries).
    target_compile_definitions(lifted PRIVATE SANDS_FAST_ENTRIES=1)
    enable_language(ASM)
    add_custom_command(OUTPUT fast_entry.S
        COMMAND "${RESOT_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/fast_entry.py" "${CMAKE_NM}" "${CMAKE_CURRENT_BINARY_DIR}/fast_entry.S"
            $<TARGET_OBJECTS:lifted>
        DEPENDS fast_entry.py $<TARGET_OBJECTS:lifted> COMMAND_EXPAND_LISTS VERBATIM)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/fast_entry.S" PROPERTIES
        COMPILE_OPTIONS "--target=${CMAKE_C_COMPILER_TARGET}")
    target_sources(sands PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/fast_entry.S")
endif()

# A host plugin loaded by the cross compiler. Depend on the .so itself so
# Ninja recompiles affected objects even if the lift has not changed.
set(fp_units "${LOCAL}/${SANDS_STAGE}/fp-units.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${fp_units}")
if(EXISTS "${fp_units}")
    file(STRINGS "${fp_units}" fp_sources)
    if(fp_sources)
        if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_C_COMPILER_VERSION MATCHES "^21[.]")
            message(FATAL_ERROR "The FP pass needs Clang 21. Prepare with SANDS_LOCALIZE_FP=0 to disable it.")
        endif()
        set(fp_pass "${CMAKE_BINARY_DIR}/localize_fp.so")
        add_custom_command(OUTPUT "${fp_pass}"
            COMMAND "${RESOT_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/localize_fp.py" "${fp_pass}"
            BYPRODUCTS "${CMAKE_BINARY_DIR}/localize_fp.inc"
            DEPENDS localize_fp.py localize_fp.cpp fp_hot.txt regs.h VERBATIM)
        set(late_passes "-fpass-plugin=${fp_pass}")
        if(addr_pass)
            list(APPEND late_passes "-fpass-plugin=${addr_pass}")
        endif()
        foreach(unit IN LISTS fp_sources)
            set_source_files_properties("${LOCAL}/${SANDS_STAGE}/${unit}" PROPERTIES
                OBJECT_DEPENDS "${fp_pass};${addr_pass}"
                COMPILE_OPTIONS "${late_passes}")
        endforeach()
    endif()
endif()

# Fetch the code of the game's routines ahead of the processor (code_ahead.cpp).
# It goes by the profile, so only a build with SANDS_PGO=use changes. The
# runtime's own routines stay as they are: they repeat within a frame and lose.
option(SANDS_CODE_AHEAD "Fetch the code of routines ahead" ON)
if(SANDS_CODE_AHEAD AND SANDS_PGO STREQUAL "use" AND CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_C_COMPILER_VERSION MATCHES "^21[.]")
        message(FATAL_ERROR "The code pass needs Clang 21. Configure with -DSANDS_CODE_AHEAD=OFF to disable it.")
    endif()
    set(ahead_pass "${CMAKE_BINARY_DIR}/code_ahead.so")
    add_custom_command(OUTPUT "${ahead_pass}"
        COMMAND "${RESOT_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/guest_addr.py" "${ahead_pass}" code_ahead.cpp
        DEPENDS guest_addr.py code_ahead.cpp VERBATIM)
    set_property(SOURCE ${LIFTED} APPEND PROPERTY OBJECT_DEPENDS "${ahead_pass}")
    target_compile_options(lifted PRIVATE "-fpass-plugin=${ahead_pass}")
endif()
