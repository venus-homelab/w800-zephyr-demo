#!/usr/bin/env python3
"""
ota-send.py —— 串口 OTA 发送器（配合设备端 `ota` shell 命令）

协议（ACK 分块，防 shell polling RX ring 溢出）：
  1) 发 `ota begin <padded_total>`（padded_total = img 长度向上取 64 整数倍）
     等 "OTA READY"
  2) 按 64B 分块发送 img（末块补 0xFF 到 64B），每块等设备回 ACK(0x06)
  3) 设备收齐 image 后打印 "OTA OK len=<n> crc=<x>"（或 "OTA ERR ..."）
  4) 可选 --commit：发 `ota commit`（RAM 自搬 + WDT 复位 → bootloader 起新固件）

用法: ota-send.py <img> [port] [--commit]
img 由 tools/pack-fls.sh 产出的 build/zephyr/zephyr.img
"""
import os
import sys
import time

import serial

CHUNK = 64
ACK = 0x06
NAK = 0x15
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
            time.sleep(0.001)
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
    if len(data) < 64 or len(data) % 4 != 0:
        print("bad img")
        return 2
    padded = (len(data) + CHUNK - 1) // CHUNK * CHUNK
    data_p = data + b"\xff" * (padded - len(data))

    s = serial.Serial(port, 115200, timeout=0.05, write_timeout=5)
    s.dtr = False
    s.rts = False
    s.reset_input_buffer()
    time.sleep(0.2)

    s.write(b"\r\n"); s.flush(); time.sleep(0.2)
    s.write(f"ota begin {padded}\r\n".encode()); s.flush()
    wait_for(s, b"OTA READY", 5.0)
    print(f"\n[ota] sending {len(data)}B ({padded}B padded, {padded//CHUNK} chunks)")

    t0 = time.time()
    for i in range(0, padded, CHUNK):
        s.write(data_p[i:i + CHUNK]); s.flush()
        t1 = time.time()
        while time.time() - t1 < 5.0:
            if s.in_waiting:
                b = s.read(1)
                if b == bytes([ACK]):
                    break
                if b == bytes([NAK]):
                    print(f"\n[ota] NAK at {i}")
                    return 3
            else:
                time.sleep(0.001)
        else:
            print(f"\n[ota] no ACK at chunk {i//CHUNK}")
            return 4
    sent = time.time() - t0
    print(f"[ota] all chunks ACKed in {sent:.1f}s")
    wait_for(s, b"OTA OK", 10.0)
    print(f"\n[ota] OK ({time.time()-t0:.1f}s)")

    if "--commit" in flags:
        s.write(b"\r\nota commit\r\n"); s.flush()
        t1 = time.time()
        while time.time() - t1 < 15:
            if s.in_waiting:
                d = s.read(s.in_waiting)
                sys.stdout.buffer.write(d); sys.stdout.buffer.flush()
            else:
                time.sleep(0.05)
    s.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
