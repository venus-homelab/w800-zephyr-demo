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

    # 先确认设备在 shell 提示符态（若不是，多半卡在 bypass）
    s.write(b"\r\n"); s.flush()
    t0 = time.time()
    probe = bytearray()
    while time.time() - t0 < 2.0:
        if s.in_waiting:
            probe += s.read(s.in_waiting)
            if b"uart:~$" in probe or b"uart:~$" in probe.replace(b"\x1b", b""):
                break
        else:
            time.sleep(0.002)
    if b"$" not in probe:
        print("[ota] 设备没有回 shell 提示符（可能卡在 bypass），请先复位设备")
        print("      probe:", repr(bytes(probe)[:120]))
        return 5
    s.reset_input_buffer()
    s.write(f"ota begin {padded}\r\n".encode()); s.flush()
    # 等 READY 行完整（"OTA READY total=NNNN\r\n"）——只等 "OTA READY" 会
    # 在图一到达就发数据，此时行尾输出跟数据撞在一起。
    wait_for(s, b"OTA READY", 5.0)
    time.sleep(0.3)
    # 清掉 READY 行的尾巴（total=NNNN\r\n），避免被当成 ACK 之前的噪声
    s.reset_input_buffer()
    print(f"\n[ota] sending {len(data)}B ({padded}B padded, {padded//CHUNK} chunks)")

    t0 = time.time()
    for i in range(0, padded, CHUNK):
        s.write(data_p[i:i + CHUNK]); s.flush()
        t1 = time.time()
        while time.time() - t1 < 5.0:
            b = s.read(1)
            if b == bytes([ACK]):
                break
            if b == bytes([NAK]):
                print(f"\n[ota] NAK at {i}")
                return 3
            if b:
                sys.stdout.buffer.write(b)
                sys.stdout.buffer.flush()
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
