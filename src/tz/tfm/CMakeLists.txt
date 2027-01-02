#-------------------------------------------------------------------------------
# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# The DICE partition's build inside TF-M, added by TF-M through
# TFM_EXTRA_PARTITION_PATHS (scripts/tfm-build.sh). The partition is the
# dispatch, its TF-M glue, the reader of BL2's image hashes, the DICE core over
# the PSA Crypto provider and the certificate and CSR builders the core
# reaches; no src/crypto/ source. The
# template walker (src/caps/tmpl.c) names no hash: its SHA-256 signing pass is
# src/caps/tmpl_digest.c, left out here; the core hashes through the provider.
# From the core's tfw_alias_cert and tfw_csr_cri no call reaches
# tfw_tmpl_digest or tfw_sha256_* (alias.c's and csr.c's digest entries are
# unreferenced, so section garbage collection drops them).
#-------------------------------------------------------------------------------
cmake_policy(SET CMP0079 NEW)

if (NOT TFW_PARTITION_DICE)
    return()
endif()

set(TFW_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)
set(TFW_DICE_GENERATED ${CMAKE_BINARY_DIR}/generated/secure_fw/partitions/tfw_dice)

add_library(tfm_app_rot_partition_tfw_dice STATIC)

target_sources(tfm_app_rot_partition_tfw_dice
    PRIVATE
        dice_partition.c
        dice_partition_tfm.c
        dice_boot_record.c
        dice_crypto_psa.c
        ${TFW_ROOT}/src/tz/dice_core.c
        ${TFW_ROOT}/src/caps/alias.c
        ${TFW_ROOT}/src/caps/csr.c
        ${TFW_ROOT}/src/caps/tmpl.c
        ${TFW_ROOT}/src/caps/uccs.c
        ${TFW_ROOT}/src/core/reader.c
        ${TFW_ROOT}/src/core/writer.c
        ${TFW_ROOT}/src/core/secure_zero.c
)

# The sources TF-M generates from tfw_dice.yaml. make tfm-secure compiles and
# links them. No src/crypto/ source is listed above, so a live reference from
# the core to one fails that link.
target_sources(tfm_app_rot_partition_tfw_dice
    PRIVATE
        ${TFW_DICE_GENERATED}/auto_generated/intermedia_tfw_dice.c
)
target_sources(tfm_partitions
    INTERFACE
        ${TFW_DICE_GENERATED}/auto_generated/load_info_tfw_dice.c
)

target_include_directories(tfm_app_rot_partition_tfw_dice
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${TFW_ROOT}/include
        ${TFW_ROOT}/src
        ${TFW_DICE_GENERATED}
)
target_include_directories(tfm_partitions
    INTERFACE
        ${TFW_DICE_GENERATED}
)

# The fixed test DICE inputs (dice_inputs_dev.c) are compiled only in a
# development build: scripts/tfm-build.sh --dev-inputs, make tfm-secure-dev.
# Any other build compiles dice_inputs_none.c in its place, so the core stays
# uninitialised and answers TFW_ERR_NOT_PROVISIONED. The build chooses the
# file, so the C carries no conditional (make lint-conditionals).
option(TFW_DICE_DEV_INPUTS "DICE partition: fixed test inputs (development only)" OFF)
if (TFW_DICE_DEV_INPUTS)
    target_sources(tfm_app_rot_partition_tfw_dice PRIVATE dice_inputs_dev.c)
else()
    target_sources(tfm_app_rot_partition_tfw_dice PRIVATE dice_inputs_none.c)
endif()

# The certificate's claims set: version 1, or version 3 with the secure image
# as the layer "s" beside "fw" (scripts/tfm-build.sh --uccs-v3, make
# tfm-secure ALIAS_UCCS_V3=1). TFW_DICE_ID_DIR holds the two headers the
# script writes for alias_tmpl_v3.c, this image's tag-id and version and the
# lengths that follow from them; TFW_HWMODEL_BOARD is the board's number.
option(TFW_DICE_UCCS_V3 "DICE partition: version 3 claims set with the secure layer" OFF)
if (TFW_DICE_UCCS_V3)
    target_sources(tfm_app_rot_partition_tfw_dice
        PRIVATE
            ${TFW_ROOT}/src/caps/alias_tmpl_v3.c
            ${TFW_ROOT}/src/caps/uccs_v3.c
            ${TFW_ROOT}/src/core/writer16.c
    )
    target_compile_definitions(tfm_app_rot_partition_tfw_dice
        PRIVATE
            TFW_ALIAS_TMPL_HEADER="alias_tmpl_v3_s.h"
            TFW_HWMODEL_BOARD=${TFW_HWMODEL_BOARD}
    )
    target_include_directories(tfm_app_rot_partition_tfw_dice PRIVATE ${TFW_DICE_ID_DIR})
else()
    target_sources(tfm_app_rot_partition_tfw_dice PRIVATE ${TFW_ROOT}/src/caps/alias_tmpl_v1.c)
endif()

# psa_crypto_config: the PSA Crypto client configuration that
# dice_crypto_psa.c's psa/crypto.h needs (TF_PSA_CRYPTO_CONFIG_FILE, so
# tf-psa-crypto/build_info.h finds psa/crypto_config.h). TF-M defines it in
# secure_fw/partitions/crypto/CMakeLists.txt whether or not the Crypto
# partition is built, and its in-tree partitions that call PSA Crypto
# (initial_attestation, protected_storage, firmware_update) link it the same way.
target_link_libraries(tfm_app_rot_partition_tfw_dice
    PRIVATE
        platform_s
        tfm_config
        tfm_sprt
        psa_crypto_config
)

target_link_libraries(tfm_partitions
    INTERFACE
        tfm_app_rot_partition_tfw_dice
)

target_compile_definitions(tfm_config
    INTERFACE
        TFW_PARTITION_DICE
)
