/*
 * W800 串口 OTA —— 应用层实现（非 SDK 的 wm_ota）
 *
 * 设计：Zephyr shell 官方 bypass（shell_set_bypass）命令 `ota begin [size]`
 * 进入 raw 接收态，随后从同一 shell 线程读 raw 字节流。
 * 协议（与 tools/ota-send.py 对齐）：
 *   ota begin [<total>]        -> 打印 "READY"
 *   <4B 头部帧> <payload 流>   串口直接发 img 文件（64B OTA 头 + payload）
 *   "OTA!" + 4B big-endian total 结束后设备校验 CRC32 并回复 "OK len=<n> crc=<x>"
 *   之后 shell 恢复正常（bootstrap 等自搬由 tools 发 ota commit 触发或复位）
 * 写目标：app_ota 分区（0x131000，0xAF000 共 704KB）
 */
#ifndef W800_OTA_H_
#define W800_OTA_H_

#include <zephyr/kernel.h>
#include <stdint.h>

/* 镜像/协议常量 */
#define W800_OTA_MAGIC      0xA0FFFF9Fu
#define W800_OTA_HEADER_LEN 64u
#define W800_OTA_PART_OFF   0x00131000u   /* app_ota 分区偏移（flash 0 基址） */
#define W800_OTA_PART_SIZE  0x000AF000u

#define W800_OTA_MAX_IMAGE  (W800_OTA_PART_SIZE - W800_OTA_HEADER_LEN)

/* 调试/自检用：flash 读写（返回 0 成功） */
int w800_flash_erase(uint32_t off, size_t len);
int w800_flash_write(uint32_t off, const void *buf, size_t len);
void w800_flash_read(uint32_t off, void *buf, size_t len);

/* 触发自搬 + 复位（commit 命令） */
int w800_ota_trigger(void);

/* 数据层（ota.c） */
int w800_ota_erase(uint32_t off, size_t len);
int w800_ota_write(uint32_t off, const void *buf, size_t len);
int w800_ota_read(uint32_t off, void *buf, size_t len);

#endif /* W800_OTA_H_ */
