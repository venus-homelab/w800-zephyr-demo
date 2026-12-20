/*
 * WinnerMicro W800 内部 flash —— 寄存器级驱动
 *
 * 寄存器（对拍源：SDK wm_flash_reg_struct.h / wm_ll_flash.h / wm_hal_flash.c
 * 与 w800-rtt-demo 的 wm_flash_min.c，均为实机验证过的命令序列）：
 *   控制器 @ 0x40002000
 *     +0x00 cmd_info: cmd[7:0] is_se[11] is_pp[12] has_data[15]
 *                     data_size[25:16](=len-1) has_address[31]
 *     +0x04 cmd_start: start[8]（写 1 启动，硬件完成后自清）
 *     +0x10 addr
 *   数据 FIFO @ 0x40000000（wm_ll_flash_write_data_to_fifo 同源）
 *   命令：WREN 0x06 / PP 0x02 / SE 0x20
 *   芯片参数：page 256B / sector 4KB
 *
 * ⚠️ 擦写期间 CPU 从 XIP 取指 = 死（rtt 项目实机铁证）：
 *   「app 区自搬」整段代码必须在 RAM 执行（见 ota/w800_ota_commit.c 的
 *   .ramfunc 段），用户数据（app_ota 区）擦写则关中断、驱动内自旋等完成。
 */

#define DT_DRV_COMPAT winnermicro_w800_flash

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/logging/log.h>
#include <soc.h>

LOG_MODULE_REGISTER(flash_w800, CONFIG_LOG_DEFAULT_LEVEL);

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
#define CI_DATASZ(n) (((uint32_t)(n) & 0x3FFu) << 16)
#define CI_HASADDR   BIT(31)

#define FLC_ADDR_MASK 0x1FFFFFFu
#define FL_PAGE       256u
#define FL_SECTOR     4096u

static const struct flash_parameters w800_flash_params = {
	.write_block_size = FL_PAGE,
	.erase_value = 0xFFu,
};

static void fl_exec(void)
{
	FLC_START = (FLC_START & 0xFFu) | FLC_START_BIT;
	while (FLC_START & FLC_START_BIT) {
	}
}

static void fl_wren(void)
{
	FLC_CMD = CI_CMD(0x06);
	fl_exec();
}

static void fl_program_page(uint32_t addr, const uint8_t *buf, uint32_t len)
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
	fl_wren();
	FLC_CMD = CI_CMD(0x02) | CI_PP | CI_HASDATA | CI_DATASZ(len - 1u) | CI_HASADDR;
	FLC_ADDR = addr & FLC_ADDR_MASK;
	fl_exec();
}

static int w800_flash_read(const struct device *dev, off_t offset, void *data,
			   size_t len)
{
	ARG_UNUSED(dev);
	memcpy(data, (const void *)(0x08000000u + (uint32_t)offset), len);
	return 0;
}

static int w800_flash_erase(const struct device *dev, off_t offset, size_t len)
{
	uint32_t addr = (uint32_t)offset;
	size_t sectors;
	unsigned int key;

	ARG_UNUSED(dev);
	if ((addr % FL_SECTOR) || (len % FL_SECTOR)) {
		return -EINVAL;
	}
	sectors = len / FL_SECTOR;
	key = irq_lock();
	while (sectors--) {
		fl_wren();
		FLC_CMD = CI_CMD(0x20) | CI_SE | CI_HASADDR;
		FLC_ADDR = addr & FLC_ADDR_MASK;
		fl_exec();
		addr += FL_SECTOR;
	}
	irq_unlock(key);
	return 0;
}

static int w800_flash_write(const struct device *dev, off_t offset,
			    const void *data, size_t len)
{
	const uint8_t *p = data;
	uint32_t addr = (uint32_t)offset;
	unsigned int key;

	ARG_UNUSED(dev);
	if ((addr % FL_PAGE) || (len % FL_PAGE)) {
		return -EINVAL;
	}
	key = irq_lock();
	while (len) {
		uint32_t n = (len > FL_PAGE) ? FL_PAGE : (uint32_t)len;

		fl_program_page(addr, p, n);
		addr += n;
		p += n;
		len -= n;
	}
	irq_unlock(key);
	return 0;
}

static const struct flash_parameters *w800_flash_get_parameters(
	const struct device *dev)
{
	ARG_UNUSED(dev);
	return &w800_flash_params;
}

static int w800_flash_init(const struct device *dev)
{
	ARG_UNUSED(dev);
	return 0;
}

static const struct flash_driver_api w800_flash_api = {
	.read = w800_flash_read,
	.write = w800_flash_write,
	.erase = w800_flash_erase,
	.get_parameters = w800_flash_get_parameters,
};

DEVICE_DT_INST_DEFINE(0, w800_flash_init, NULL, NULL, NULL,
		      POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEVICE,
		      &w800_flash_api);
