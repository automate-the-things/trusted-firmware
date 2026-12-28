# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The DICE partition's non-secure smoke image (#608 slice 9a), built against
# the api_ns tree a TF-M build exports, with no tf-m-tests and no pin of its
# own. The api_ns tree signs it for BL2 itself (its NS_TARGET_NAME flow): the
# secure build's non-secure key, slot layout and MCUboot settings. CI's
# tfm-secure job configures it as:
#
#   cmake -S test/tfm/ns_dice_smoke -B NS_BUILD -G Ninja \
#     -DCONFIG_SPE_PATH=TFM_BUILD/api_ns   the TF-M build's export
#     -DTFW_SMOKE_EXPECTED_DIR=build/host/tfm_smoke   make tfm-smoke-expected's directory
#     -DPython3_EXECUTABLE=TFM_WORK/venv/bin/python   (imgtool's modules)
#
# and boots NS_BUILD/bin/tfw_dice_smoke_signed.bin with scripts/tfm-qemu-run.sh.
cmake_minimum_required(VERSION 3.21)

# A relative TFW_SMOKE_EXPECTED_DIR names a directory of the repository
# (build/host/tfm_smoke).
if(DEFINED TFW_SMOKE_EXPECTED_DIR)
	get_filename_component(TFW_SMOKE_EXPECTED_DIR "${TFW_SMOKE_EXPECTED_DIR}" ABSOLUTE
		BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
endif()

foreach(v CONFIG_SPE_PATH TFW_SMOKE_EXPECTED_DIR)
	if(NOT DEFINED ${v} OR NOT EXISTS "${${v}}")
		message(FATAL_ERROR "${v} ('${${v}}') is not set or does not exist")
	endif()
endforeach()

# The api_ns toolchain file reads the platform's processor and architecture
# (TFM_SYSTEM_*) when project() loads it.
include("${CONFIG_SPE_PATH}/platform/cpuarch.cmake")
set(TFM_TOOLCHAIN_FILE "${CONFIG_SPE_PATH}/cmake/toolchain_ns_GNUARM.cmake" CACHE FILEPATH
	"the api_ns tree's non-secure toolchain file")
set(CROSS_COMPILE arm-none-eabi CACHE STRING "the cross-compiler prefix")
set(CMAKE_TOOLCHAIN_FILE "${TFM_TOOLCHAIN_FILE}")
list(APPEND CMAKE_MODULE_PATH "${CONFIG_SPE_PATH}/cmake")

project(tfw_dice_smoke LANGUAGES C ASM)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

# The api_ns tree: tfm_api_ns (the PSA client API and the secure veneers),
# platform_ns (startup, the UART, the non-secure linker script's regions) and
# the signing of NS_TARGET_NAME's binary into bin/<name>_signed.bin.
set(NS_TARGET_NAME tfw_dice_smoke)
add_subdirectory("${CONFIG_SPE_PATH}" "${CMAKE_BINARY_DIR}/spe")

add_executable(tfw_dice_smoke main.c syscalls.c)
set_target_properties(tfw_dice_smoke PROPERTIES
	SUFFIX ".axf"
	RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)
target_include_directories(tfw_dice_smoke PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/../../../include"
	"${TFW_SMOKE_EXPECTED_DIR}"
)
# Strict warnings on the smoke's own source, not on TF-M's sources it
# compiles (tfm_api_ns's PUBLIC sources and the client API above).
set_source_files_properties(main.c syscalls.c PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Werror")
# tfm_api_ns_tz: psa_call over the TrustZone veneers (the secure build's
# s_veneers.o); the api_ns tree leaves the client API choice to the image.
target_link_libraries(tfw_dice_smoke PRIVATE tfm_api_ns_tz tfm_api_ns platform_ns)
target_link_options(tfw_dice_smoke PRIVATE "-Wl,-Map=${CMAKE_BINARY_DIR}/bin/tfw_dice_smoke.map")

# The non-secure linker script the api_ns tree exports, preprocessed with the
# platform's region definitions as TF-M's own non-secure images are.
target_add_scatter_file(tfw_dice_smoke "${CONFIG_SPE_PATH}/platform/linker_scripts")

# bin/tfw_dice_smoke.bin, the input of the api_ns tree's signing.
add_convert_to_bin_target(tfw_dice_smoke)
