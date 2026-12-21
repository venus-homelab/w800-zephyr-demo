# W800-Zephyr-demo out-of-tree module（arch/soc/board/dts 由
# module.yml 的 roots 挂接；驱动文件在此直接编入 zephyr）

# 仓库根 include/（zephyr/arch/csky/*.h：arch.h/exception.h/thread.h 等）
zephyr_include_directories(include)

zephyr_sources_ifdef(CONFIG_UART_W800 drivers/serial/uart_w800.c)
zephyr_sources_ifdef(CONFIG_GPIO_W800 drivers/gpio/gpio_w800.c)
zephyr_sources_ifdef(CONFIG_CSKY_CORET_TIMER drivers/timer/csky_coret.c)
zephyr_sources_ifdef(CONFIG_FLASH_W800 drivers/flash/w800_flash.c)
zephyr_sources_ifdef(CONFIG_FLASH_W800 ota/w800_ota.c)
zephyr_sources_ifdef(CONFIG_FLASH_W800 ota/w800_ota_shell.c)
zephyr_sources_ifdef(CONFIG_W800_OTA ota/w800_ota_commit.c)
zephyr_sources_ifdef(CONFIG_W800_OTA ota/w800_ota_shell_test.c)
