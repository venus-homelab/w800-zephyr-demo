/*
 * W800 串口 OTA —— shell 命令 + bypass 接收状态机
 *
 * 流程（与 tools/ota-send.py 对齐）：
 *   ota begin              → 进入 raw bypass 接收态，打印 "OTA READY"
 *   [img 字节流]           → 边收边写 app_ota 分区（0x131000 起 0xAF000）
 *   "OTA!" + u32 BE total  → 结束标记；设备 flush 尾块、校验 64B 头与 payload CRC，
 *                            打印 "OTA OK len=<n> crc=<hex>" / "OTA ERR ..."
 *   ota commit             → 自搬（RAM 代码）+ OTA 复位 → bootloader 跳新固件
 *   ota abort              → 放弃接收（回到 shell）
 *   ota info               → 打印 app_ota 现存的头部摘要
 *
 * 协议自定（Zephyr 集成无官方 W800 传输层）；图像格式与 SDK wm_ota_ops
 * 完全一致：magic 0xA0FFFF9F、64B 头、hd_checksum = 反转 CRC32(头前 60B)、
 * org_checksum = 反转 CRC32(payload)——同分区表下 bootloader 也能直接解。
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_backend.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/logging/log.h>
#include <stdlib.h>
#include <string.h>

#include "w800_ota.h"

LOG_MODULE_REGISTER(w800_ota, CONFIG_LOG_DEFAULT_LEVEL);

#define OTA_BUF_SIZE  1024u
#define OTA_END_MAGIC "OTA!"
#define OTA_END_LEN   4u
#define OTA_END_WIN   (OTA_END_LEN + 4u)

/* ---------------- 接收状态 ---------------- */
static struct {
	int active;
	uint32_t got;		/* payload 已收字节 */
	uint32_t addr;		/* 下一块写入偏移（flash 0 基址） */
	uint32_t erased;	/* 已擦到（4K 对齐） */
	uint32_t buf_len;
	uint8_t  buf[OTA_BUF_SIZE];
} rx;

static uint8_t  ota_hdr[W800_OTA_HEADER_LEN];
static uint32_t ota_hdr_len;
static int      ota_hdr_ok;		/* 头 64B 已收齐 */
static int      ota_payload_phase;
static uint32_t ota_crc;		/* payload 反转 CRC32 中间量 */
static uint32_t ota_crc_hdr;		/* 头前 60B 反转 CRC32 */
static int      ota_finished;
static int      ota_err;
static uint32_t ota_end_total;

/* ---------------- CRC32（反射多项式 0xEDB88320） ---------------- */
static const uint32_t crc_nib_tab[16] = {
	0x00000000,0x1DB71064,0x3B6E20C8,0x26D930AC,0x76DC4190,0x6B6B51F4,0x4DB26158,0x5005713C,
	0xEDB88320,0xF00F9344,0xD6D6A3E8,0xCB61B38C,0x9B64C2B0,0x86D3D2D4,0xA00AE278,0xBDBDF21C
};

static uint32_t crc32_update(uint32_t c, const uint8_t *p, size_t n)
{
	while (n--) {
		c ^= *p++;
		c = (c >> 4) ^ crc_nib_tab[c & 0xF];
		c = (c >> 4) ^ crc_nib_tab[c & 0xF];
	}
	return c;
}

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | p[3];
}

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ota_rx_reset(void)
{
	memset(&rx, 0, sizeof(rx));
	rx.addr = W800_OTA_PART_OFF;
	rx.erased = W800_OTA_PART_OFF;
	ota_hdr_len = 0;
	ota_hdr_ok = 0;
	ota_payload_phase = 0;
	ota_crc = 0xFFFFFFFFu;
	ota_crc_hdr = 0;
	ota_finished = 0;
	ota_err = 0;
	ota_end_total = 0;
}

/* ---------------- flash ---------------- */
static int ota_ensure_erased(uint32_t end)
{
	uint32_t part_end = W800_OTA_PART_OFF + W800_OTA_PART_SIZE;

	while (rx.erased < end) {
		if (rx.erased + 4096u > part_end) {
			return -ENOSPC;
		}
		if (w800_ota_erase(rx.erased, 4096u) != 0) {
			return -EIO;
		}
		rx.erased += 4096u;
	}
	return 0;
}

static int ota_flush_buf(void)
{
	uint32_t n = rx.buf_len;
	uint32_t a = rx.addr;
	uint8_t *p = rx.buf;
	uint8_t page[256];

	if (!n) {
		return 0;
	}
	while (n) {
		uint32_t chunk = (n > 256u) ? 256u : n;

		memset(page, 0xFF, sizeof(page));
		memcpy(page, p, chunk);
		if (w800_ota_write(a, page, 256u) != 0) {
			return -EIO;
		}
		a += 256u;
		p += chunk;
		n -= chunk;
	}
	rx.addr = a;
	rx.buf_len = 0;
	return 0;
}

/* 头部校验：对齐 SDK wm_ota_ops check_header 全条件 */
static int ota_check_header(void)
{
	uint32_t magic = le32(ota_hdr + 0);

	if (magic != W800_OTA_MAGIC) {
		return -EINVAL;
	}
	{
		uint32_t attr = le32(ota_hdr + 4);
		uint32_t img_type = attr & 0xFu;
		uint32_t gzip = (attr >> 16) & 1u;
		uint32_t compress = (attr >> 20) & 3u;

		if (img_type == 0u || img_type == 0x0Eu) {
			return -EINVAL;
		}
		if (gzip != 0u) {
			return -EINVAL;
		}
		if (compress >= 2u) {
			return -EINVAL;
		}
	}
	{
		uint32_t img_addr = le32(ota_hdr + 8);
		uint32_t img_len = le32(ota_hdr + 12);
		uint32_t hdr_addr = le32(ota_hdr + 16);
		uint32_t upg_addr = le32(ota_hdr + 20);
		uint32_t exp_ota = 0x08000000u + W800_OTA_PART_OFF + 0x400u;
		uint32_t exp_app = 0x08000000u + 0x0000f000u + 0x400u;

		if (img_addr != exp_ota && img_addr != exp_app) {
			return -EINVAL;
		}
		if (img_len > (W800_OTA_PART_SIZE - W800_OTA_HEADER_LEN)) {
			return -ENOSPC;
		}
		if (hdr_addr != 0x08000000u + W800_OTA_PART_OFF &&
		    hdr_addr != 0x08000000u + 0x0000f000u) {
			return -EINVAL;
		}
		if (upg_addr != 0u && upg_addr != 0x08000000u + W800_OTA_PART_OFF) {
			return -EINVAL;
		}
	}
	{
		uint32_t hd = le32(ota_hdr + 60);

		if (hd != (ota_crc_hdr ^ 0xFFFFFFFFu)) {
			return -EBADMSG;
		}
	}
	{
		uint32_t org = le32(ota_hdr + 24);

		if (org != 0u && org != (ota_crc ^ 0xFFFFFFFFu)) {
			return -EBADMSG;
		}
	}
	return 0;
}

static void ota_print_result(const struct shell *sh)
{
	if (ota_err) {
		shell_print(sh, "OTA ERR err=%d", ota_err);
		return;
	}
	shell_print(sh, "OTA OK len=%u crc=%08x",
		    (unsigned int)rx.got,
		    (unsigned int)(ota_crc ^ 0xFFFFFFFFu));
}

/* 结束：flush 尾块 + 全量校验 */
static void ota_finish(const struct shell *sh)
{
	if (ota_finished) {
		return;
	}
	if (!ota_err && rx.buf_len) {
		if (ota_flush_buf() != 0) {
			ota_err = -EIO;
		}
	}
	if (!ota_err && ota_end_total &&
	    ota_end_total != (rx.got + W800_OTA_HEADER_LEN)) {
		ota_err = -EINVAL;
	}
	if (!ota_err) {
		int r = ota_check_header();

		if (r) {
			ota_err = r;
		}
	}
	ota_finished = 1;
	ota_print_result(sh);
}

/* 吞一个 payload 字节进缓冲/CRC（不处理结束标记） */
static void ota_push_payload(uint8_t c)
{
	if (rx.buf_len == OTA_BUF_SIZE) {
		if (ota_flush_buf() != 0) {
			ota_err = -EIO;
			return;
		}
	}
	rx.buf[rx.buf_len++] = c;
	rx.got++;
	ota_crc = crc32_update(ota_crc, &c, 1);
}

/* 处理一串原始字节 */
static void ota_handle_bytes(const struct shell *sh, const uint8_t *d, size_t n)
{
	static uint8_t win[OTA_END_WIN];
	static uint32_t win_len;
	size_t i;

	for (i = 0; i < n; i++) {
		uint8_t c = d[i];

		if (ota_finished) {
			break;
		}
		/* 头部阶段：收满 64B 为止 */
		if (!ota_payload_phase) {
			if (ota_hdr_len < W800_OTA_HEADER_LEN) {
				ota_hdr[ota_hdr_len++] = c;
				if (ota_hdr_len == W800_OTA_HEADER_LEN) {
					ota_payload_phase = 1;
					ota_hdr_ok = 1;
					ota_crc_hdr = crc32_update(0xFFFFFFFFu,
								   ota_hdr, 60u);
				}
				continue;
			}
		}
		/* payload 阶段：8B 滑窗优先判结束标记 */
		if (win_len < OTA_END_WIN) {
			win[win_len++] = c;
		} else {
			memmove(win, win + 1, OTA_END_WIN - 1);
			win[OTA_END_WIN - 1] = c;
		}
		if (win_len == OTA_END_WIN &&
		    memcmp(win, OTA_END_MAGIC, OTA_END_LEN) == 0) {
			ota_end_total = be32(win + OTA_END_LEN);
			ota_finish(sh);
			break;
		}
		ota_push_payload(c);
		if (ota_err) {
			ota_finish(sh);
			break;
		}
	}
}

/* bypass 回调：在 shell 线程内被调用（shell_set_bypass 态） */
static void ota_bypass(const struct shell *sh, uint8_t *data, size_t len)
{
	ota_handle_bytes(sh, data, len);
	if (ota_finished) {
		shell_set_bypass(sh, NULL);
	}
}

/* ---------------- shell 命令 ---------------- */
static int cmd_ota_begin(const struct shell *sh, size_t argc, char **argv)
{
	if (argc >= 2) {
		char *end;
		unsigned long v = strtoul(argv[1], &end, 0);

		if (*end != '\0' || v == 0 ||
		    v > (W800_OTA_PART_SIZE - W800_OTA_HEADER_LEN)) {
			shell_error(sh, "bad size");
			return -EINVAL;
		}
	}
	ota_rx_reset();
	shell_print(sh, "OTA READY");
	shell_set_bypass(sh, ota_bypass);
	return 0;
}

static int cmd_ota_abort(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	ota_rx_reset();
	shell_print(sh, "OTA ABORT");
	return 0;
}

static int cmd_ota_info(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t hdr[W800_OTA_HEADER_LEN];
	uint32_t magic;

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	if (w800_ota_read(W800_OTA_PART_OFF, hdr, sizeof(hdr)) != 0) {
		shell_error(sh, "read fail");
		return -EIO;
	}
	magic = le32(hdr);
	shell_print(sh, "app_ota @ 0x%08x size 0x%x magic=%08x %s",
		    W800_OTA_PART_OFF, W800_OTA_PART_SIZE, magic,
		    magic == W800_OTA_MAGIC ? "OK" : "(empty/invalid)");
	if (magic == W800_OTA_MAGIC) {
		shell_print(sh, "  img_addr=%08x img_len=%u hdr_addr=%08x ver=%s",
			    le32(hdr + 8), le32(hdr + 12), le32(hdr + 16),
			    (const char *)(hdr + 32));
	}
	shell_print(sh, "  rx state: active=%d got=%u buf_len=%u",
		    rx.active, (unsigned int)rx.got, (unsigned int)rx.buf_len);
	return 0;
}

static int cmd_ota_commit(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(sh, "OTA COMMIT");
	(void)w800_ota_trigger();	/* 见 ota/w800_ota_commit.c */
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(ota_cmds,
	SHELL_CMD(begin, NULL, "Enter raw OTA receive mode", cmd_ota_begin),
	SHELL_CMD(abort, NULL, "Abort OTA receive", cmd_ota_abort),
	SHELL_CMD(info, NULL, "Show app_ota partition info", cmd_ota_info),
	SHELL_CMD(commit, NULL, "Self-copy and reboot into new firmware", cmd_ota_commit),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(ota, &ota_cmds, "串口 OTA（写 app_ota 分区）", NULL);
