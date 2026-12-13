#-------------------------------------------------------------------------------
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The DICE layer as a TF-M Application RoT partition (#608 slice 3, ruling
# 1024 (a)). TF-M adds this directory as a subdirectory of its secure build
# when scripts/tfm-build.sh names it in TFM_EXTRA_PARTITION_PATHS, with
# tfw_dice_manifest_list.yaml in TFM_EXTRA_MANIFEST_LIST_FILES, and
# -DTFM_PARTITION_TFW_DICE=ON.
#
# The partition is the same sources the host suites test
# (test_dice_partition, test_dice_partition_tfm) plus TF-M's generated
# files, and the Measured Boot client it reads the NS measurement through.
# TFW_MEASURED_BOOT_DIR is the Measured Boot partition's directory the build
# script found (tf-m-extras' partitions/measured_boot at the pin).
#-------------------------------------------------------------------------------

if (NOT TFM_PARTITION_TFW_DICE)
    return()
endif()

cmake_minimum_required(VERSION 3.21)
cmake_policy(SET CMP0079 NEW)

get_filename_component(TFW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../.. ABSOLUTE)
set(TFW_DICE_GEN ${CMAKE_BINARY_DIR}/generated/tfw_dice)
set(TFW_MB_API_SRC ${TFW_MEASURED_BOOT_DIR}/interface/src/measured_boot_api.c)
set(TFW_MB_API_INC ${TFW_MEASURED_BOOT_DIR}/interface/include)

if (NOT EXISTS ${TFW_MB_API_SRC} OR NOT EXISTS ${TFW_MB_API_INC}/measured_boot_api.h)
    message(FATAL_ERROR "TFM_PARTITION_TFW_DICE needs the Measured Boot client: "
                        "${TFW_MB_API_SRC} and ${TFW_MB_API_INC}/measured_boot_api.h "
                        "(TFW_MEASURED_BOOT_DIR=${TFW_MEASURED_BOOT_DIR})")
endif()

add_library(tfm_app_rot_partition_tfw_dice STATIC)

target_sources(tfm_app_rot_partition_tfw_dice
    PRIVATE
        tfw_dice_partition.c
        ${TFW_ROOT}/src/tz/dice_partition.c
        ${TFW_ROOT}/src/tz/dice_service.c
        ${TFW_ROOT}/src/crypto/deviceid_p256.c
        ${TFW_ROOT}/src/crypto/sha256.c
        ${TFW_ROOT}/src/caps/alias.c
        ${TFW_ROOT}/src/caps/tmpl.c
        ${TFW_ROOT}/src/caps/uccs.c
        ${TFW_ROOT}/src/core/reader.c
        ${TFW_ROOT}/src/core/writer.c
        ${TFW_ROOT}/src/core/secure_zero.c
        ${TFW_ROOT}/src/third_party/micro-ecc/uECC.c
        ${TFW_MB_API_SRC}
        ${TFW_DICE_GEN}/auto_generated/intermedia_tfw_dice.c
)

# micro-ecc is third-party: its warnings are not ours to fix (as mk/host.mk).
set_source_files_properties(${TFW_ROOT}/src/third_party/micro-ecc/uECC.c
    PROPERTIES COMPILE_OPTIONS "-w"
)

target_sources(tfm_partitions
    INTERFACE
        ${TFW_DICE_GEN}/auto_generated/load_info_tfw_dice.c
)

target_include_directories(tfm_app_rot_partition_tfw_dice
    PRIVATE
        ${TFW_DICE_GEN}
        ${TFW_ROOT}/include
        ${TFW_ROOT}/src
        ${TFW_ROOT}/src/crypto
        ${TFW_ROOT}/src/third_party/micro-ecc
        ${TFW_MB_API_INC}
)

# The secp256r1-only micro-ecc set mk/boot.mk's UECC_DEFS and
# mk/arch/cortex-m.mk's ARCH_UECC_CFLAGS give our Cortex-M images.
target_compile_definitions(tfm_app_rot_partition_tfw_dice
    PRIVATE
        uECC_SUPPORTS_secp160r1=0
        uECC_SUPPORTS_secp192r1=0
        uECC_SUPPORTS_secp224r1=0
        uECC_SUPPORTS_secp256k1=0
        uECC_SUPPORTS_secp256r1=1
        uECC_SUPPORT_COMPRESSED_POINT=0
        uECC_OPTIMIZATION_LEVEL=0
        uECC_PLATFORM=uECC_arch_other
        uECC_WORD_SIZE=4
)

target_link_libraries(tfm_app_rot_partition_tfw_dice
    PRIVATE
        platform_s
        tfm_sprt
        psa_interface
        psa_crypto_config
)

target_link_libraries(tfm_partitions
    INTERFACE
        tfm_app_rot_partition_tfw_dice
)

target_compile_definitions(tfm_config
    INTERFACE
        TFM_PARTITION_TFW_DICE
)
