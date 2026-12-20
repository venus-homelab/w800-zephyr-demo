# SPDX-License-Identifier: Apache-2.0

zephyr_compile_options(-mcpu=ck804ef)
zephyr_ld_options(-mcpu=ck804ef)

zephyr_sources(vector.S soc.c bt_mark.c)
zephyr_include_directories(.)

set(SOC_LINKER_SCRIPT
    ${CMAKE_CURRENT_LIST_DIR}/../../../include/zephyr/arch/csky/linker.ld
    CACHE INTERNAL "")
