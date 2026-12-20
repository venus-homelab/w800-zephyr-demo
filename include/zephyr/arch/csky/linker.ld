/*
 * CSKY 链接脚本（W800：XIP flash + SRAM，对照 arch/mips/linker.ld 模板）
 *
 * 内存区域由 DTS 生成（CONFIG_SRAM_BASE_ADDRESS / CONFIG_FLASH_BASE_ADDRESS 等），
 * 板级 DTS 保证：flash 起 0x0800f400（app 区，BootROM 跳转点）、SRAM 288K。
 */

#include <zephyr/linker/sections.h>
#include <zephyr/linker/linker-defs.h>
#include <zephyr/linker/linker-tool.h>

/* Zephyr 通用 ramfunc.ld 使用 MPU_ALIGN()，CSKY 无 MPU 概念——给个 fallback，
 * 否则 CONFIG_ARCH_HAS_RAMFUNC_SUPPORT 触发的通用片段展开成未定义符号 */
#define MPU_ALIGN(region_size) . = ALIGN(4)

#define _VECTOR_SECTION_NAME        vectors
#define _RESET_SECTION_NAME         reset
#define _VDATA_SECTION_NAME         vdata

/* Zephyr 通用片段（common-rom.ld/common-ram.ld 的 ITERABLE_SECTION_*）
 * 依赖这两个宏定位（缺了会落到 VMA 0） */
#define ROMABLE_REGION              FLASH
#define RAMABLE_REGION              SRAM

MEMORY
{
    FLASH (rx)  : ORIGIN = CONFIG_FLASH_BASE_ADDRESS, LENGTH = KB(CONFIG_FLASH_SIZE)
    SRAM  (rwx) : ORIGIN = CONFIG_SRAM_BASE_ADDRESS, LENGTH = KB(CONFIG_SRAM_SIZE)
    /* Used by and documented in include/linker/intlist.ld */
    IDT_LIST  (wx)      : ORIGIN = 0xFFFFF7FF, LENGTH = 2K
}

REGION_ALIAS("REGION_TEXT", FLASH);
REGION_ALIAS("REGION_RODATA", FLASH);
REGION_ALIAS("REGION_DATA_VMA", SRAM);
REGION_ALIAS("REGION_DATA_LMA", FLASH);
REGION_ALIAS("REGION_BSS", SRAM);

ENTRY(CONFIG_KERNEL_ENTRY)

PROVIDE (__memory_base = CONFIG_SRAM_BASE_ADDRESS);
PROVIDE (__memory_size = CONFIG_SRAM_SIZE * 1024);
PROVIDE (__stack = CONFIG_SRAM_BASE_ADDRESS + CONFIG_SRAM_SIZE * 1024 - 8);

SECTIONS
{

#include <zephyr/linker/rel-sections.ld>

    /* 硬件向量表（flash 常驻；启动时 reset.S 拷到 RAM 的 irq_vectors） */
    SECTION_PROLOGUE(_VECTOR_SECTION_NAME,,)
    {
	. = ALIGN(1024);
	KEEP(*(.vectors))
    } GROUP_LINK_IN(REGION_TEXT)

    SECTION_PROLOGUE(_RESET_SECTION_NAME,,)
    {
	. = ALIGN(16);
	KEEP(*(.reset))
    } GROUP_LINK_IN(REGION_TEXT)

    SECTION_PROLOGUE(_TEXT_SECTION_NAME,,)
    {
	. = ALIGN(4);
	*(.text)
	*(".text.*")
	*(.gnu.linkonce.t.*)
    } GROUP_LINK_IN(REGION_TEXT)

    __rodata_region_start = .;
#include <zephyr/linker/common-rom.ld>
#include <snippets-rom-sections.ld>
#include <zephyr/linker/thread-local-storage.ld>

    SECTION_PROLOGUE(_RODATA_SECTION_NAME,,)
    {
	. = ALIGN(8);
	*(.rodata)
	*(.rodata.*)
	*(.gnu.linkonce.r.*)
	*(.rodata1)
#include <snippets-rodata.ld>
    } GROUP_LINK_IN(REGION_RODATA)

#include <zephyr/linker/cplusplus-rom.ld>
    __rodata_region_end = .;

    __data_load_start = LOADADDR(_DATA_SECTION_NAME);
    __data_region_load_start = LOADADDR(_DATA_SECTION_NAME);

    SECTION_DATA_PROLOGUE(_DATA_SECTION_NAME,,)
    {
	. = ALIGN(8);
	_image_ram_start = .;
	__data_ram_start = .;
	__data_region_start = .;

	*(.data)
	*(.data.*)
	*(.gnu.linkonce.d.*)
	*(.sdata)
	*(.sdata.*)

	/* RAM 向量表副本（VBR 目标；reset.S 从 flash 拷入。
	 * 1024 对齐满足 VBR 对齐要求，rtt 项目 .vdata 段同款） */
	. = ALIGN(1024);
	__vdata_start = .;
	KEEP(*(.vdata))
	KEEP(*(.vdata.*))
	__vdata_end = .;

	__data_region_end = .;

#include <snippets-rwdata.ld>
    } GROUP_DATA_LINK_IN(REGION_DATA_VMA, REGION_DATA_LMA)

    /* RAM 执行段（.ramfunc）：VMA 在 SRAM、LMA 在 flash，启动时由
     * z_data_copy 一并拷入 RAM。OTA 自搬必须整段在 RAM 执行（擦写期间
     * XIP 取指 = 死，rtt 实机铁证）。 */
    SECTION_DATA_PROLOGUE(.ramfunc,,)
    {
	. = ALIGN(4);
	__ramfunc_start = .;
	KEEP(*(.ramfunc))
	KEEP(*(".ramfunc.*"))
#include <snippets-ramfunc-section.ld>
	__ramfunc_end = .;
    } GROUP_DATA_LINK_IN(REGION_DATA_VMA, REGION_DATA_LMA)
    __ramfunc_size = __ramfunc_end - __ramfunc_start;
    __ramfunc_load_start = LOADADDR(.ramfunc);

#include <zephyr/linker/common-ram.ld>
#include <snippets-ram-sections.ld>
#include <snippets-data-sections.ld>

    __data_ram_end = .;

    SECTION_DATA_PROLOGUE(_BSS_SECTION_NAME,(NOLOAD),)
    {
	. = ALIGN(4);
	__bss_start = .;
	*(.dynbss)
	*(.sbss)
	*(.sbss.*)
	*(.bss)
	*(.bss.*)
	*(.gnu.linkonce.b.*)
	*(.scommon)
	COMMON_SYMBOLS
	__bss_end = ALIGN(4);
    } GROUP_LINK_IN(REGION_BSS)

    SECTION_DATA_PROLOGUE(_NOINIT_SECTION_NAME,(NOLOAD),)
    {
	*(.noinit)
	*(.noinit.*)
#include <snippets-noinit.ld>
    } GROUP_LINK_IN(REGION_BSS)

#include <zephyr/linker/cplusplus-ram.ld>
#include <snippets-sections.ld>
#include <zephyr/linker/ram-end.ld>

    GROUP_END(SRAM)

#include <zephyr/linker/debug-sections.ld>

    SECTION_PROLOGUE(.csky.attributes, 0,)
    {
	KEEP(*(.csky.attributes))
	KEEP(*(.gnu.attributes))
    }

    /DISCARD/ : { *(.note.GNU-stack) *(.gnu_debuglink) *(.gnu.lto_*) *(.csky_stack_size) }
}
