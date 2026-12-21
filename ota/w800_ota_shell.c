/*
 * W800 串口 OTA —— shell 命令 + ACK 分块阻塞接收
 *
 * 为什么用 ACK 分块：shell 的 polling backend 收字节靠 10ms 定时器 +
 * 64B RX ring，115200 下 64B 只需 5.5ms，不流控必溢出。改成：PC 发 64B →
 * 设备收满处理完写 flash → 回 1B ACK → PC 再发下一块。
 *
 * 为什么不用 shell_set_bypass：bypass 的唤醒走 RXRDY 信号 + 16B 读缓冲，
 * 与 shell 输出缓冲/行尾字节的时序脆弱（实测 READY 被插队、镜像错位 1
 * 字节、chunk 时有时无）。改为在 ota begin handler 里阻塞轮询接收
 * （ota_blocking_recv，双路读 ring buffer + UART FIFO），时序完全自控。
 *
 * 协议（与 tools/ota-send.py 对齐）：
 *   ota begin <total>      → 打印 "OTA READY total=<n>"，随即阻塞接收
 *   [64B chunk]*           → 每块处理完回 ACK(0x06)，
 *                            最后一块处理完打印 "OTA OK len=.. crc=.." 或 "OTA ERR .."
 *   ota commit             → RAM 自搬 + 复位
 *   ota abort / info
 *
 * 图像格式与 SDK wm_ota_ops 完全一致：magic 0xA0FFFF9F、64B 头、
 * hd_checksum = 反转 CRC32(头前 60B)、org_checksum = 反转 CRC32(payload)。
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/shell/shell_backend.h>
#include <zephyr/shell/shell_uart.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/logging/log.h>
#include <stdlib.h>
#include <string.h>

#include "w800_ota.h"

LOG_MODULE_REGISTER(w800_ota, CONFIG_LOG_DEFAULT_LEVEL);

#define OTA_CHUNK      64u
#define OTA_ACK        0x06u
#define OTA_NAK        0x15u
#define OTA_BUF_SIZE   256u	/* flash 页写缓冲 */
#define OTA_END_MAGIC  "OTA!"
#define OTA_END_LEN    4u

static const struct device *ota_console(void)
{
	return DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
}

static void ota_putc(uint8_t c)
{
	uart_poll_out(ota_console(), c);
}

/* 直接走 UART 输出一行（绕过 shell 的输出缓冲：ota 是 raw 字节流协议，
 * 期间 shell 线程被阻塞占据，shell_print 的缓冲 flush 时机不可控——
 * 实测 READY 的剩余部分会被后来的 ota_putc 打点插队）。 */
static void ota_puts(const char *s)
{
	while (*s) {
		ota_putc((uint8_t)*s++);
	}
}

/* ---------------- 接收状态 ---------------- */
static struct {
	int active;
	uint32_t received;	/* 已收字节（含 64B 头与尾部 padding） */
	uint32_t real_total;	/* 头里 img_len + 64；0 = 未知（头还没到） */
	uint32_t addr;		/* 下一块写入偏移 */
	uint32_t erased;	/* 已擦到（4K 对齐） */
	uint32_t fill;		/* 本 64B 块已收 */
	uint8_t  chunk[OTA_CHUNK];
	uint32_t buf_len;
	uint8_t  buf[OTA_BUF_SIZE];
} rx;

static uint8_t  ota_hdr[W800_OTA_HEADER_LEN];
static uint32_t ota_hdr_len;
static int      ota_payload_phase;
static uint32_t ota_crc;		/* payload 反转 CRC32 中间量 */
static uint32_t ota_crc_hdr;		/* 头前 60B 反转 CRC32 */
static int      ota_finished;
static int      ota_err;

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
	ota_payload_phase = 0;
	ota_crc = 0xFFFFFFFFu;
	ota_crc_hdr = 0;
	ota_finished = 0;
	ota_err = 0;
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

	while (n) {
		uint32_t chunk = (n > 256u) ? 256u : n;

		memset(page, 0xFF, sizeof(page));
		memcpy(page, p, chunk);
		if (ota_ensure_erased(a + 256u) != 0) {
			return -ENOSPC;
		}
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

/* 头校验：对齐 SDK wm_ota_ops_check_header（能查的全查） */
static int ota_check_header(void)
{
	uint32_t magic = le32(ota_hdr + 0);
	uint32_t attr, img_type, gzip, compress;
	uint32_t img_addr, img_len, hdr_addr, upg_addr;
	uint32_t exp_ota = 0x08000000u + W800_OTA_PART_OFF + 0x400u;
	uint32_t exp_app = 0x08000000u + 0x0000f000u + 0x400u;

	if (magic != W800_OTA_MAGIC) {
		return -EINVAL;
	}
	attr = le32(ota_hdr + 4);
	img_type = attr & 0xFu;
	gzip = (attr >> 16) & 1u;
	compress = (attr >> 20) & 3u;
	if (img_type == 0u || img_type == 0x0Eu || gzip != 0u || compress >= 2u) {
		return -EINVAL;
	}
	img_addr = le32(ota_hdr + 8);
	img_len = le32(ota_hdr + 12);
	hdr_addr = le32(ota_hdr + 16);
	upg_addr = le32(ota_hdr + 20);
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
	if (le32(ota_hdr + 60) != ota_crc_hdr) {
		ota_putc('H');
		ota_putc('C');
		ota_putc('X');
		{
			static const char hx[] = "0123456789abcdef";
			uint32_t a = le32(ota_hdr + 60);
			uint32_t b2 = ota_crc_hdr;
			int i;
			for (i = 28; i >= 0; i -= 4) { ota_putc(hx[(a >> i) & 0xF]); }
			ota_putc(' ');
			for (i = 28; i >= 0; i -= 4) { ota_putc(hx[(b2 >> i) & 0xF]); }
		}
		return -EBADMSG;
	}
	{
		uint32_t org = le32(ota_hdr + 24);

		if (org != 0u && org != ota_crc) {
			ota_putc('O');
			ota_putc('C');
			ota_putc('X');
			{
				static const char hx[] = "0123456789abcdef";
				uint32_t a = org;
				uint32_t b2 = ota_crc;
				int i;
				for (i = 28; i >= 0; i -= 4) { ota_putc(hx[(a >> i) & 0xF]); }
				ota_putc(' ');
				for (i = 28; i >= 0; i -= 4) { ota_putc(hx[(b2 >> i) & 0xF]); }
			}
			return -EBADMSG;
		}
	}
	return 0;
}


/* 恢复 shell polling timer（OTA 接收结束后必须恢复，否则 shell 收不到输入） */
static void ota_restore_shell_rx(const struct shell *sh)
{
	struct shell_uart_polling *sh_uart =
		(struct shell_uart_polling *)sh->iface->ctx;

	k_timer_start(&sh_uart->rx_timer, K_MSEC(CONFIG_SHELL_BACKEND_SERIAL_RX_POLL_PERIOD),
		      K_MSEC(CONFIG_SHELL_BACKEND_SERIAL_RX_POLL_PERIOD));
}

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
	if (!ota_err && rx.received < rx.real_total) {
		ota_err = -EINVAL;
	}
	if (!ota_err) {
		int r = ota_check_header();

		if (r) {
			ota_err = r;
		}
	}
	ota_finished = 1;
	if (ota_err) {
		shell_print(sh, "\r\nOTA ERR err=%d\r\n", ota_err);
	} else {
		shell_print(sh, "\r\nOTA OK len=%u crc=%08x\r\n",
			    (unsigned int)rx.real_total,
			    (unsigned int)ota_crc);
	}
	ota_restore_shell_rx(sh);
}

/* 处理一段有效镜像 [abs_off, abs_off+n)：头 64B 单独留存并解析 img_len，
 * payload 增量算反转 CRC32；全部字节进缓冲落 flash（app_ota 里存完整 img）。 */
static int ota_process(uint32_t abs_off, const uint8_t *d, uint32_t n)
{
	uint32_t i = 0;



	while (i < n) {
		uint32_t cur = abs_off + i;
		uint32_t take = n - i;

		/* 落 flash（含头） */
		if (rx.buf_len == OTA_BUF_SIZE) {
			if (ota_flush_buf() != 0) {
				return -EIO;
			}
		}
		{
			uint32_t t = OTA_BUF_SIZE - rx.buf_len;

			if (t > take) {
				t = take;
			}
			memcpy(rx.buf + rx.buf_len, d + i, t);
			rx.buf_len += t;
			take = t;
		}
		/* 分类累计：头 / payload */
		{
			uint32_t h_end = W800_OTA_HEADER_LEN;

			if (cur < h_end) {
				uint32_t h = h_end - cur;

				if (h > take) {
					h = take;
				}
				memcpy(ota_hdr + ota_hdr_len, d + i, h);
				ota_hdr_len += h;
				if (ota_hdr_len == W800_OTA_HEADER_LEN) {
					uint32_t img_len = le32(ota_hdr + 12);

					if (img_len == 0u ||
					    img_len > W800_OTA_PART_SIZE -
						       W800_OTA_HEADER_LEN) {
						return -ENOSPC;
					}
					rx.real_total = img_len + W800_OTA_HEADER_LEN;
					ota_payload_phase = 1;
					ota_crc_hdr = crc32_update(0xFFFFFFFFu,
								   ota_hdr, 60u);
				}
				if (h < take) {
					ota_crc = crc32_update(ota_crc, d + i + h, take - h);
				}
			} else {
				ota_crc = crc32_update(ota_crc, d + i, take);
			}
		}
		i += take;
		if (rx.buf_len == OTA_BUF_SIZE) {
			if (ota_flush_buf() != 0) {
				return -EIO;
			}
		}
	}
	return 0;
}

/* 阻塞接收：在 shell 命令 handler 里直接轮询 UART（不用 shell_set_bypass）。
 * 为什么不用 bypass：bypass 的唤醒靠 RXRDY 信号 + shell 16B 读缓冲，时序
 * 脆弱（实测 ota-send 首块 no ACK、残留数据串扰、ota begin 行尾的 \n 被
 * 当成数据让镜像错位 1 字节）。阻塞接收完全由本函数掌控，简单可靠。 */
static void ota_blocking_recv(const struct shell *sh, uint32_t total)
{
	uint32_t got = 0;
	uint32_t last_rx = k_uptime_get_32();

	/* 从 shell transport 的 ring buffer 读（不要直接 uart_poll_in：shell 的
	 * polling timer 每 10ms 会把 UART RX FIFO 读空进 ring buffer，直接
	 * 读 UART 会跟它抢数据）。shell transport 的 read 是线程安全的。 */
	while (got < total) {
		uint8_t buf[16];
		size_t cnt = 0;
		size_t k;

		/* 双路读：先取 shell ring buffer（timer 搬进去的），没有则直读
		 * UART FIFO（timer 没跑时数据还在 FIFO）。两者都试，不会漏字节。 */
		(void)sh->iface->api->read(sh->iface, buf, sizeof(buf), &cnt);
		if (cnt == 0) {
			uint8_t d17;

			if (uart_poll_in(ota_console(), &d17) == 0) {
				buf[0] = d17;
				cnt = 1;
			}
		}
		if (cnt == 0) {
			if ((k_uptime_get_32() - last_rx) > 10000u) {
				shell_print(sh, "OTA ERR timeout at %u", got);
				ota_restore_shell_rx(sh);
				return;
			}
			/* 忙轮询（不用 k_sleep）：k_sleep(1ms) 实际可能睡 1~2 tick →
			 * 吞吐 < 115200 线速 → FIFO(64B) 溢 → 丢字节 → 块错位
			 * （实测 chunk1 无 ACK、chunk2 才 ACK = 缺字节在等下一块补）。 */
			continue;
		}
		last_rx = k_uptime_get_32();
		for (k = 0; k < cnt; k++) {
			uint8_t c = buf[k];

			rx.chunk[rx.fill++] = c;
			if (rx.fill < OTA_CHUNK) {
				continue;
			}
			rx.fill = 0;
			got += OTA_CHUNK;
			{
				uint32_t valid = OTA_CHUNK;
				uint32_t before = rx.received;

				rx.received += OTA_CHUNK;
				if (ota_payload_phase) {
					if (before >= rx.real_total) {
						valid = 0;
					} else if (before + OTA_CHUNK > rx.real_total) {
						valid = rx.real_total - before;
					}
				}
				if (valid) {
					int pr = ota_process(before, rx.chunk, valid);

					if (pr != 0) {
						ota_err = pr;
						ota_finish(sh);
						return;
					}
				}
			}
			ota_putc(OTA_ACK);
			if (ota_payload_phase && rx.received >= rx.real_total) {
				ota_finish(sh);
				return;
			}
		}
	}
	ota_finish(sh);
}

/* ---------------- shell 命令 ---------------- */
static int cmd_ota_begin(const struct shell *sh, size_t argc, char **argv)
{
	char *end;
	unsigned long v;

	if (argc != 2) {
		shell_error(sh, "usage: ota begin <total>");
		return -EINVAL;
	}
	v = strtoul(argv[1], &end, 0);
	if (*end != '\0' || v <= W800_OTA_HEADER_LEN ||
	    (v % OTA_CHUNK) != 0 || v > W800_OTA_PART_SIZE) {
		shell_error(sh, "bad size (must be multiple of 64)");
		return -EINVAL;
	}
	ota_rx_reset();
	rx.active = 1;
	/* 清掉残留字节（上一轮/行尾）：ring buffer（shell polling timer 搬进去
	 * 的，含 \r\n 的 \n）+ UART RX FIFO 都要清，否则镜像头部错位 1 字节
	 * （实测 err=-28 ENOSPC）。 */
	{
		uint8_t junk[16];
		size_t cnt = 0;

		do {
			(void)sh->iface->api->read(sh->iface, junk, sizeof(junk), &cnt);
		} while (cnt > 0);
		while (uart_poll_in(ota_console(), (uint8_t *)junk) == 0) {
		}
	}
	{
		char msg[32];
		int n = 0;
		uint32_t vv = (uint32_t)v;
		const char *p = "OTA READY total=";

		while (*p) {
			msg[n++] = *p++;
		}
		{
			char tmp[12];
			int t = 0;

			if (vv == 0) {
				tmp[t++] = '0';
			}
			while (vv) {
				tmp[t++] = (char)('0' + (vv % 10));
				vv /= 10;
			}
			while (t) {
				msg[n++] = tmp[--t];
			}
		}
		msg[n++] = '\n';
		msg[n] = '\0';
		ota_puts(msg);
	}
	{
		/* 停掉 shell polling backend 的 RX 定时器：它每 10ms 把 UART RX
		 * FIFO 读空搬进 shell ring buffer，会和我们的接收抢字节（实测
		 * 时好时坏的根因）。OTA 期间由 ota_blocking_recv 独占 UART RX。 */
		struct shell_uart_polling *sh_uart =
			(struct shell_uart_polling *)sh->iface->ctx;
		k_timer_stop(&sh_uart->rx_timer);
	}
	ota_blocking_recv(sh, (uint32_t)v);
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
	return 0;
}

static int cmd_ota_commit(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);
	shell_print(sh, "OTA COMMIT");
	(void)w800_ota_trigger();
	return 0;
}

SHELL_STATIC_SUBCMD_SET_CREATE(ota_cmds,
	SHELL_CMD(begin, NULL, "Enter raw OTA receive mode: ota begin <total>", cmd_ota_begin),
	SHELL_CMD(abort, NULL, "Abort OTA receive", cmd_ota_abort),
	SHELL_CMD(info, NULL, "Show app_ota partition info", cmd_ota_info),
	SHELL_CMD(commit, NULL, "Self-copy and reboot into new firmware", cmd_ota_commit),
	SHELL_SUBCMD_SET_END);

SHELL_CMD_REGISTER(ota, &ota_cmds, "Serial OTA (write app_ota partition)", NULL);
