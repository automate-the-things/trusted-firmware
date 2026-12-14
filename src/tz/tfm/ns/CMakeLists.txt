#-------------------------------------------------------------------------------
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Our non-secure application on TF-M (#608 slice 3), built against the secure
# build's api_ns the way tf-m-extras' examples/tf-m-example-ns-app is, whose
# CMake this follows. scripts/tfm-build.sh configures it with:
#
#   -DCONFIG_SPE_PATH=<secure build>/api_ns
#   -DTFM_TOOLCHAIN_FILE=<secure build>/api_ns/cmake/toolchain_ns_GNUARM.cmake
#   -DTFM_EXTRAS_REPO_PATH=<tf-m-extras at the pin>
#
# The application is main.c and dice_report.c over src/tz/tz_s_client.c, the
# DICE partition's NS client; psa_manifest/sid.h (TFW_DICE_SERVICE_HANDLE)
# is the one api_ns installs from the secure build's manifest list.
#-------------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.21)

if (NOT DEFINED CONFIG_SPE_PATH OR NOT EXISTS ${CONFIG_SPE_PATH})
    message(FATAL_ERROR "CONFIG_SPE_PATH = ${CONFIG_SPE_PATH} is not the secure build's api_ns")
endif()
set(TFW_NS_STUBS ${TFM_EXTRAS_REPO_PATH}/examples/tf-m-example-ns-app/syscalls_stub.c)
if (NOT EXISTS ${TFW_NS_STUBS})
    message(FATAL_ERROR "TFM_EXTRAS_REPO_PATH = ${TFM_EXTRAS_REPO_PATH} has no ${TFW_NS_STUBS}")
endif()

list(APPEND CMAKE_MODULE_PATH ${CONFIG_SPE_PATH}/cmake)
include(${CONFIG_SPE_PATH}/platform/cpuarch.cmake)
include(${CONFIG_SPE_PATH}/cmake/spe_config.cmake)
if (NOT DEFINED TFM_TOOLCHAIN_FILE)
    set(TFM_TOOLCHAIN_FILE ${CONFIG_SPE_PATH}/cmake/toolchain_ns_GNUARM.cmake)
endif()
include(${TFM_TOOLCHAIN_FILE})
project("tfw-ns" LANGUAGES C ASM)

get_filename_component(TFW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../.. ABSOLUTE)

add_executable(tfm_ns)

# The exported TF-M interfaces.
add_subdirectory(${CONFIG_SPE_PATH} ${CMAKE_BINARY_DIR}/spe)

target_sources(tfm_ns
    PRIVATE
        main.c
        dice_report.c
        ${TFW_ROOT}/src/tz/tz_s_client.c
        ${CONFIG_SPE_PATH}/interface/src/os_wrapper/tfm_ns_interface_bare_metal.c
        # GNU Arm 11.3.Rel1 and later leave _read, _write and the rest
        # unresolved: tf-m-extras' example carries the stubs, taken from it.
        $<$<C_COMPILER_ID:GNU>:${TFW_NS_STUBS}>
)

target_include_directories(tfm_ns
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${TFW_ROOT}/include
        ${TFW_ROOT}/src/tz
)

target_link_libraries(tfm_ns
    PRIVATE
        tfm_api_ns
)
if (CONFIG_TFM_USE_TRUSTZONE)
    target_link_libraries(tfm_ns
        PRIVATE
            tfm_api_ns_tz
    )
endif()

set_target_properties(tfm_ns PROPERTIES
    SUFFIX ".axf"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

target_add_scatter_file(tfm_ns ${CONFIG_SPE_PATH}/platform/linker_scripts)

target_link_options(tfm_ns
    PRIVATE
        $<$<C_COMPILER_ID:GNU>:-Wl,-Map=${CMAKE_BINARY_DIR}/bin/tfm_ns.map>
)

add_convert_to_bin_target(tfm_ns)
