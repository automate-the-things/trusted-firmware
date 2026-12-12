# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The DICE partition's non-secure smoke image (#608 slice 9a), built against
# the api_ns tree a TF-M build exports, with no tf-m-tests and no pin of its
# own, and signed for BL2 with TF-M's own signing wrapper and the non-secure
# key of the TF-M checkout. CI's tfm-secure job configures it as:
#
#   cmake -S test/tfm/ns_dice_smoke -B NS_BUILD -G Ninja \
#     -DCONFIG_SPE_PATH=TFM_BUILD/api_ns   the TF-M build's export
#     -DTFM_SOURCE=TFM_WORK/tf-m           the TF-M checkout (signing wrapper, key)
#     -DTFW_SMOKE_EXPECTED_DIR=build/host/tfm_smoke   make tfm-smoke-expected's directory
#     -DPython3_EXECUTABLE=TFM_WORK/venv/bin/python
#
# and boots NS_BUILD/tfw_dice_smoke_signed.bin with scripts/tfm-qemu-run.sh.
cmake_minimum_required(VERSION 3.21)

# A relative TFW_SMOKE_EXPECTED_DIR names a directory of the repository
# (build/host/tfm_smoke).
if(DEFINED TFW_SMOKE_EXPECTED_DIR)
	get_filename_component(TFW_SMOKE_EXPECTED_DIR "${TFW_SMOKE_EXPECTED_DIR}" ABSOLUTE
		BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
endif()

foreach(v CONFIG_SPE_PATH TFM_SOURCE TFW_SMOKE_EXPECTED_DIR)
	if(NOT DEFINED ${v} OR NOT EXISTS "${${v}}")
		message(FATAL_ERROR "${v} ('${${v}}') is not set or does not exist")
	endif()
endforeach()

# The non-secure slot's layout, preprocessed by the secure build (api_ns
# sits in that build's directory): the signing wrapper reads the slot size
# from it.
if(NOT DEFINED TFM_NS_LAYOUT)
	get_filename_component(_tfm_build "${CONFIG_SPE_PATH}" DIRECTORY)
	file(GLOB_RECURSE _layouts "${_tfm_build}/*signing_layout_ns*.o")
	list(SORT _layouts)
	list(LENGTH _layouts _n)
	if(_n EQUAL 0)
		message(FATAL_ERROR "no signing_layout_ns*.o under ${_tfm_build}; set TFM_NS_LAYOUT")
	endif()
	list(GET _layouts 0 TFM_NS_LAYOUT)
endif()
message(STATUS "tfw_dice_smoke: the non-secure slot layout is ${TFM_NS_LAYOUT}")

set(TFM_TOOLCHAIN_FILE "${CONFIG_SPE_PATH}/cmake/toolchain_ns_GNUARM.cmake" CACHE FILEPATH
	"the api_ns tree's non-secure toolchain file")
set(CROSS_COMPILE arm-none-eabi CACHE STRING "the cross-compiler prefix")
set(CMAKE_TOOLCHAIN_FILE "${TFM_TOOLCHAIN_FILE}")
list(APPEND CMAKE_MODULE_PATH "${CONFIG_SPE_PATH}/cmake")

project(tfw_dice_smoke LANGUAGES C ASM)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

# The api_ns tree: tfm_api_ns (the PSA client API and the secure veneers) and
# platform_ns (startup, the UART, the non-secure linker script's regions).
add_subdirectory("${CONFIG_SPE_PATH}" "${CMAKE_BINARY_DIR}/spe")

add_executable(tfw_dice_smoke main.c)
set_target_properties(tfw_dice_smoke PROPERTIES SUFFIX ".axf")
target_include_directories(tfw_dice_smoke PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/../../../include"
	"${TFW_SMOKE_EXPECTED_DIR}"
)
target_compile_options(tfw_dice_smoke PRIVATE -Wall -Wextra -Werror)
target_link_libraries(tfw_dice_smoke PRIVATE tfm_api_ns platform_ns)
target_link_options(tfw_dice_smoke PRIVATE
	"-Wl,-Map=${CMAKE_BINARY_DIR}/tfw_dice_smoke.map"
	--specs=nosys.specs
)

# The non-secure linker script, preprocessed with the platform's region
# definitions as TF-M's own non-secure images are.
target_add_scatter_file(tfw_dice_smoke "${CONFIG_SPE_PATH}/platform/linker_scripts/tfm_common_ns.ld")
if(TARGET platform_region_defs)
	target_link_libraries(tfw_dice_smoke_scatter PRIVATE platform_region_defs)
endif()

# The binary BL2 loads, signed with TF-M's wrapper for the non-secure slot:
# the header padded in, the full public key (BL2 holds its hash), the boot
# record measured boot reads.
set(SMOKE_BIN "${CMAKE_BINARY_DIR}/tfw_dice_smoke.bin")
set(SMOKE_SIGNED "${CMAKE_BINARY_DIR}/tfw_dice_smoke_signed.bin")
set(TFM_SIGN_WRAPPER "${TFM_SOURCE}/bl2/ext/mcuboot/scripts/wrapper/wrapper.py" CACHE FILEPATH
	"TF-M's imgtool wrapper")
set(TFM_NS_KEY "${TFM_SOURCE}/bl2/ext/mcuboot/root-EC-P256_1.pem" CACHE FILEPATH
	"the non-secure image's signing key (TF-M's default, a development key)")
add_custom_command(TARGET tfw_dice_smoke POST_BUILD
	COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:tfw_dice_smoke>" "${SMOKE_BIN}"
	COMMAND "${Python3_EXECUTABLE}" "${TFM_SIGN_WRAPPER}"
		-v 0.0.0
		--layout "${TFM_NS_LAYOUT}"
		-k "${TFM_NS_KEY}"
		--public-key-format full
		--align 1
		--pad
		--pad-header
		-H 0x400
		-s 1
		--measured-boot-record
		"${SMOKE_BIN}" "${SMOKE_SIGNED}"
	BYPRODUCTS "${SMOKE_BIN}" "${SMOKE_SIGNED}"
	VERBATIM
)
