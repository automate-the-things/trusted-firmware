# SPDX-License-Identifier: AGPL-3.0-or-later
# SPDX-License-Identifier: commercial
#
# Compiles TF-M's BL2 for an STMicroelectronics platform so that it programs no
# option byte (row #608; src/tz/tfm/bl2_no_option_bytes.h says how), with no
# file of TF-M changed.
#
# scripts/tfm-build.sh names this file in CMAKE_PROJECT_INCLUDE, so CMake reads
# it after every project() of TF-M's. The work waits for the end of the top
# directory, when the platform has given platform_bl2 its sources: the header
# goes ahead of low_level_security.c, the one file that uses the three macros,
# and of no other file. Configuring fails where the target is missing or does
# not hold that file exactly once.

function(tfw_bl2_no_option_bytes header)
    if(NOT TARGET platform_bl2)
        message(FATAL_ERROR "tfm-bl2-no-option-bytes: TF-M has no target platform_bl2")
    endif()
    get_target_property(sources platform_bl2 SOURCES)
    list(FILTER sources INCLUDE REGEX "/low_level_security\\.c$")
    list(LENGTH sources n)
    if(NOT n EQUAL 1)
        message(FATAL_ERROR "tfm-bl2-no-option-bytes: platform_bl2 has ${n} low_level_security.c, wanted 1")
    endif()
    set_property(SOURCE "${sources}" TARGET_DIRECTORY platform_bl2
        APPEND PROPERTY COMPILE_OPTIONS "-include" "${header}")
endfunction()

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    cmake_path(SET TFW_BL2_HEADER NORMALIZE
        "${CMAKE_CURRENT_LIST_DIR}/../src/tz/tfm/bl2_no_option_bytes.h")
    cmake_language(DEFER CALL tfw_bl2_no_option_bytes "${TFW_BL2_HEADER}")
endif()
