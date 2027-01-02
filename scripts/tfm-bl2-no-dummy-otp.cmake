# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Compiles TF-M's BL2 for an STMicroelectronics platform with a blank one-time
# storage area (#1555; src/tz/tfm/bl2_blank_otp.c), with no file of TF-M
# changed. The platform's own area, otp_provision.c, holds TF-M's public dummy
# keys, seeds and trusted key hashes, whatever TFM_DUMMY_PROVISIONING says.
#
# scripts/tfm-build.sh names this file in CMAKE_PROJECT_INCLUDE when it builds
# without --dev-inputs, so CMake reads it after every project() of TF-M's. The
# work waits for the end of the top directory, when the platform has given bl2
# its sources. Configuring fails where the target is missing or does not hold
# that file exactly once.

function(tfw_bl2_no_dummy_otp blank)
    if(NOT TARGET bl2)
        message(FATAL_ERROR "tfm-bl2-no-dummy-otp: TF-M has no target bl2")
    endif()
    get_target_property(sources bl2 SOURCES)
    set(filled ${sources})
    list(FILTER filled INCLUDE REGEX "/otp_provision\\.c$")
    list(LENGTH filled n)
    if(NOT n EQUAL 1)
        message(FATAL_ERROR "tfm-bl2-no-dummy-otp: bl2 has ${n} otp_provision.c, wanted 1")
    endif()
    list(REMOVE_ITEM sources ${filled})
    set_property(TARGET bl2 PROPERTY SOURCES ${sources} "${blank}")
endfunction()

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    cmake_path(SET TFW_BL2_BLANK_OTP NORMALIZE
        "${CMAKE_CURRENT_LIST_DIR}/../src/tz/tfm/bl2_blank_otp.c")
    cmake_language(DEFER CALL tfw_bl2_no_dummy_otp "${TFW_BL2_BLANK_OTP}")
endif()
