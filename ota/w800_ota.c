/*
 * W800 串口 OTA —— 数据层：写 app_ota 分区
 */

#include <zephyr/kernel.h>
#include <zephyr/drivers/flash.h>
#include "w800_ota.h"

static const struct device *ota_flash_dev(void)
{
	return DEVICE_DT_GET(DT_NODELABEL(flash0));
}

int w800_ota_erase(uint32_t off, size_t len)
{
	return flash_erase(ota_flash_dev(), (off_t)off, len);
}

int w800_ota_write(uint32_t off, const void *buf, size_t len)
{
	return flash_write(ota_flash_dev(), (off_t)off, buf, len);
}

int w800_ota_read(uint32_t off, void *buf, size_t len)
{
	return flash_read(ota_flash_dev(), (off_t)off, buf, len);
}

/* 写入 64K 对齐的流式接收：按 64K 窗口凑齐后擦扇区（4K 粒度）再整块写。
 * 简化版（先做 reg 测试）：每次收到 4K 对齐块擦 4K 再写。 */
