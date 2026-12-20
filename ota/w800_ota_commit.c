/*
 * W800 OTA —— RAM 自搬 + OTA 复位（commit）
 *
 * 为什么必须整段 RAM 执行（rtt 项目两次事故铁证）：
 *   - W800 是 XIP，app 代码从 flash 取指。擦写 flash 时 XIP 读 = 垃圾/挂死。
 *   - 自搬目标正是 app 区：擦掉首扇区后，任何还留在 flash 里的代码都取不到。
 *   - 所以「擦、写、复位」全部在 .ramfunc（链接到 SRAM、启动时由
 *     z_data_copy 从 flash 拷入）里完成，最后在 RAM 内直接 WDT 复位，绝不返回。
 *
 * ⚠️ 段内禁止一切跨段调用（rtt 教训：bsr 是 PC 相对偏移，搬到 RAM 后指向
 *    错误位置）；只允许调用本段内函数、访问 RAM 数据。
 *
 * 源 = app_ota（0x131000，完整 OTA img：64B 头 + payload）
 * 目标 = app 区（0xf000 头 + 0xf400 起 payload），与 bootloader 期望一致。
 */

#include <stdint.h>
#include <string.h>
#include <zephyr/kernel.h>
#include "w800_ota.h"

#define FLC_BASE   0x40002000u
#define FLC_CMD    (*(volatile uint32_t *)(FLC_BASE + 0x00u))
#define FLC_START  (*(volatile uint32_t *)(FLC_BASE + 0x04u))
#define FLC_ADDR   (*(volatile uint32_t *)(FLC_BASE + 0x10u))
#define FL_FIFO(i) (*(volatile uint32_t *)(0x40000000u + (uint32_t)(i) * 4u))

#define FLC_START_BIT BIT(8)
#define CI_CMD(c)    ((uint32_t)(c) & 0xFFu)
#define CI_SE        BIT(11)
#define CI_PP        BIT(12)
#define CI_HASDATA   BIT(15)
#define CI_DATASZ(n) ((((uint32_t)(n)) & 0x3FFu) << 16)
#define CI_HASADDR   BIT(31)
#define FLC_ADDR_MASK 0x1FFFFFFu
#define FL_PAGE       256u
#define FL_SECTOR     4096u

#define WDT_BASE   0x40011600u
#define WDT_LOAD   (*(volatile uint32_t *)(WDT_BASE + 0x00u))
#define WDT_CTRL   (*(volatile uint32_t *)(WDT_BASE + 0x08u))
#define WDT_INTCLR (*(volatile uint32_t *)(WDT_BASE + 0x0Cu))

#define APP_HEADER_OFF  0x0000f000u
#define APP_RUN_OFF     0x0000f400u
#define XIP_BASE        0x08000000u

static uint8_t sbuf[FL_PAGE];	/* .bss，RAM 常驻 */

/* ---- RAM 内 flash 原语（全部 __ramfunc，段内互调，无外部依赖） ---- */
__ramfunc static void rc_exec(void)
{
	FLC_START = (FLC_START & 0xFFu) | FLC_START_BIT;
	while (FLC_START & FLC_START_BIT) {
	}
}

__ramfunc static void rc_wren(void)
{
	FLC_CMD = CI_CMD(0x06);
	rc_exec();
}

__ramfunc static void rc_page(uint32_t addr, const uint8_t *buf, uint32_t len)
{
	uint32_t words = (len + 3u) / 4u;
	uint32_t i, j;

	for (i = 0; i < words; i++) {
		uint32_t v = 0;

		for (j = 0; j < 4u; j++) {
			if (i * 4u + j < len) {
				v |= (uint32_t)buf[i * 4u + j] << (8u * j);
			}
		}
		FL_FIFO(i) = v;
	}
	rc_wren();
	FLC_CMD = CI_CMD(0x02) | CI_PP | CI_HASDATA | CI_DATASZ(len - 1u) | CI_HASADDR;
	FLC_ADDR = addr & FLC_ADDR_MASK;
	rc_exec();
}

__ramfunc static void rc_erase(uint32_t addr)
{
	rc_wren();
	FLC_CMD = CI_CMD(0x20) | CI_SE | CI_HASADDR;
	FLC_ADDR = addr & FLC_ADDR_MASK;
	rc_exec();
}

/* 自搬 + 复位（入口在 RAM，永不返回） */
__ramfunc static void rc_run(uint32_t total)
{
	uint32_t payload_len;
	uint32_t erase_end;
	uint32_t s;
	uint32_t pa;
	uint32_t i;

	if (total <= W800_OTA_HEADER_LEN || total > W800_OTA_PART_SIZE) {
		total = 0;
	}
	payload_len = total - W800_OTA_HEADER_LEN;
	erase_end = APP_RUN_OFF + payload_len;

	/* 停 CORET（擦写期间 ISR 取指 = 死；rtt 同款） */
	*(volatile uint32_t *)0xE000E010u = 0u;

	/* 1) 擦目标扇区：0xf000 起覆盖到 payload 末尾 */
	for (s = APP_HEADER_OFF; s < erase_end; s += FL_SECTOR) {
		rc_erase(s);
	}

	/* 2) 头 64B → 0xf000（256B 页写，尾 0xFF；0xf040~0xf3ff 保持擦除态） */
	if (total != 0u) {
		for (i = 0; i < W800_OTA_HEADER_LEN; i++) {
			sbuf[i] = *(const volatile uint8_t *)(XIP_BASE +
							      W800_OTA_PART_OFF + i);
		}
		for (i = W800_OTA_HEADER_LEN; i < FL_PAGE; i++) {
			sbuf[i] = 0xFFu;
		}
		rc_page(APP_HEADER_OFF, sbuf, FL_PAGE);

		/* 3) payload → 0xf400 起，逐页 256B */
		for (pa = APP_RUN_OFF; pa < erase_end; pa += FL_PAGE) {
			uint32_t n = FL_PAGE;

			if (pa + n > erase_end) {
				n = erase_end - pa;
			}
			for (i = 0; i < n; i++) {
				sbuf[i] = *(const volatile uint8_t *)(XIP_BASE +
								      W800_OTA_PART_OFF +
								      W800_OTA_HEADER_LEN +
								      (pa - APP_RUN_OFF) + i);
			}
			for (i = n; i < FL_PAGE; i++) {
				sbuf[i] = 0xFFu;
			}
			rc_page(pa, sbuf, FL_PAGE);
		}
	}

	/* 4) WDT 立即复位（在 RAM 里做，不返回 flash 代码） */
	WDT_CTRL = 0u;
	WDT_INTCLR = 1u;
	WDT_LOAD = 0x100u;
	WDT_CTRL = 0x3u;
	while (1) {
	}
}

extern char __ramfunc_start[];
extern char __ramfunc_end[];
extern char __ramfunc_load_start[];

/* 从 flash 调用：拷 ramfunc 到 RAM，然后跳进去执行自搬 */
int w800_ota_trigger(void)
{
	uint32_t total;
	uint32_t rsz = (uint32_t)(__ramfunc_end - __ramfunc_start);

	if (rsz == 0) {
		return -ENOTSUP;
	}
	total = *(const volatile uint32_t *)(XIP_BASE + W800_OTA_PART_OFF + 12u) +
		W800_OTA_HEADER_LEN;
	if (total <= W800_OTA_HEADER_LEN || total > W800_OTA_PART_SIZE) {
		return -EINVAL;
	}
	memcpy(__ramfunc_start, __ramfunc_load_start, rsz);
	rc_run(total);
	return 0;
}
