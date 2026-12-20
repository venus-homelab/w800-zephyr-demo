/*
 * OTA 自检 shell 命令（开发期）：fltest / erasetest / dumptest
 * 只在 app_ota 区擦写，不碰 app 区，安全。
 */
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include "w800_ota.h"

static int cmd_fltest(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t off = W800_OTA_PART_OFF;
	uint8_t wbuf[256], rbuf[256];
	int i, r;

	if (argc > 1) {
		off = (uint32_t)strtoul(argv[1], NULL, 0);
	}
	if (off < W800_OTA_PART_OFF || off + 4096 > W800_OTA_PART_OFF + W800_OTA_PART_SIZE) {
		shell_error(sh, "out of app_ota");
		return -EINVAL;
	}
	for (i = 0; i < 256; i++) wbuf[i] = (uint8_t)(off + i);
	r = w800_ota_erase(off, 4096);
	if (r) { shell_error(sh, "erase %d", r); return r; }
	r = w800_ota_write(off, wbuf, 256);
	if (r) { shell_error(sh, "write %d", r); return r; }
	r = w800_ota_read(off, rbuf, 256);
	if (r) { shell_error(sh, "read %d", r); return r; }
	if (memcmp(wbuf, rbuf, 256) != 0) {
		shell_error(sh, "mismatch");
		return -EIO;
	}
	shell_print(sh, "fltest OK @ %08x", off);
	return 0;
}

SHELL_CMD_REGISTER(fltest, NULL, "flash self-test in app_ota region", cmd_fltest);
