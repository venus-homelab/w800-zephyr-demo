#!/usr/bin/env python3
"""
ota-send.py —— 串口 OTA 发送器（配合设备端 shell 的 `ota` 命令）
协议：
  1) shell 发 `ota begin` → 等 "OTA READY"
  2) 直接发 img 文件字节（64B OTA 头 + payload）
  3) 发结束标记 b"OTA!" + struct.pack(">I", len(img))
  4) 等 "OTA OK len=... crc=..." / "OTA ERR ..."
  5) 可选 `ota commit`（自搬+复位）——自搬后设备重启，bootloader 起新固件
用法: ota-send.py <img> [port] [--commit]
img 由 tools/pack-fls.sh 产出的 build/zephyr/zephyr.img（同烧录件）
"""
import os
import struct
import sys
import time

import serial

END_MAGIC = b"OTA!"


def wait_for(s, needle: bytes, timeout: float):
    buf = bytearray()
    t0 = time.time()
    while time.time() - t0 < timeout:
        if s.in_waiting:
            d = s.read(s.in_waiting)
            buf.extend(d)
            sys.stdout.buffer.write(d)
            sys.stdout.buffer.flush()
            if needle in bytes(buf):
                return bytes(buf)
        else:
            time.sleep(0.002)
    raise TimeoutError(f"timeout waiting for {needle!r}")


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    flags = {a for a in sys.argv[1:] if a.startswith("--")}
    if len(args) < 1:
        print(__doc__)
        return 1
    img = args[0]
    port = args[1] if len(args) > 1 else os.environ.get("PORT", "/dev/ttyUSB0")
    data = open(img, "rb").read()
    if len(data) < 64:
        print("img too small")
        return 2

    s = serial.Serial(port, 115200, timeout=0.05, write_timeout=5)
    s.dtr = False
    s.rts = False
    s.reset_input_buffer()
    time.sleep(0.3)

    s.write(b"\r\n"); s.flush(); time.sleep(0.2)
    s.write(b"ota begin\r\n"); s.flush()
    wait_for(s, b"OTA READY", 5.0)
    print("\n[ota] sending", len(data), "bytes")
    t0 = time.time()
    chunk = 1024
    for off in range(0, len(data), chunk):
        s.write(data[off:off + chunk])
        s.flush()
    s.write(END_MAGIC + struct.pack(">I", len(data)))
    s.flush()
    print(f"[ota] sent in {time.time()-t0:.1f}s, waiting result")
    r = wait_for(s, b"OTA OK", 60.0)
    if b"OTA ERR" in r:
        print("\n[ota] FAIL")
        return 3
    print(f"\n[ota] OK ({time.time()-t0:.1f}s)")

    if "--commit" in flags:
        s.write(b"\r\nota commit\r\n"); s.flush()
        t1 = time.time()
        log = bytearray()
        while time.time() - t1 < 15:
            if s.in_waiting:
                d = s.read(s.in_waiting)
                log.extend(d)
                sys.stdout.buffer.write(d)
                sys.stdout.buffer.flush()
            else:
                time.sleep(0.05)
    s.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
