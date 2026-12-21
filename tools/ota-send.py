#!/usr/bin/env python3
"""
ota-send.py —— 串口 OTA 发送器（配合设备端 `ota` shell 命令）

照 w800-rtt-demo/tools/ota-full-test.py 的关键做法：
  - **单线程全程持有串口连续读取**，从开脚本到结束一直读 log（UART TX FIFO
    只有 32B，读慢了输出就丢）
  - **从不 reset_input_buffer**（除了一开始的同步）；设备输出全留在 log 里，
    判断用「累加 log」而不是「当前返回值」
  - 等 READY 用超时循环（60s），等 ACK 用 15s（不是 5s）
  - 开头发 4 次 `\\r\\n` 等 shell 活过来

协议（ACK 分块 64B）：
  1) `ota begin <padded_total>`（padded = 长度向上取 64 整数倍）
  2) 每 64B 块：发块 → 等 ACK(0x06) / NAK(0x15)
  3) 收齐后设备打印 "OTA OK len=<n> crc=<x>"（或 "OTA ERR ..."）
  4) 可选 --commit：`ota commit`（RAM 自搬 + WDT 复位 → bootloader 起新固件）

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

    s = serial.Serial(port, 115200, timeout=0.05, write_timeout=2)
    s.dtr = False
    s.rts = False
    s.reset_input_buffer()
    log = bytearray()
    time.sleep(0.5)

    # ---- 等 shell 活过来（RTT 同款：\r\n 脉冲）----
    for _ in range(4):
        s.write(b"\r\n"); s.flush(); time.sleep(0.2)
        if s.in_waiting:
            log.extend(s.read(s.in_waiting))
    time.sleep(0.3)

    # ---- 发 ota begin，等 READY（累加 log 判断，60s 超时）----
    s.write(f"ota begin {padded}\r\n".encode()); s.flush()
    t0 = time.time()
    while time.time() - t0 < 60:
        if s.in_waiting:
            log.extend(s.read(s.in_waiting))
        if b"OTA READY" in bytes(log):
            break
        time.sleep(0.05)
    else:
        print("no OTA READY in 60s; log tail:", repr(bytes(log[-200:])))
        return 4
    print(f"[tx] READY seen, sending {len(data)} B ({padded//CHUNK} chunks)")

    # ---- 逐块发 + 等 ACK（15s 超时）----
    seq, off = 1, 0
    t_start = time.time()
    while off < padded:
        chunk = data_p[off:off + CHUNK]
        s.write(chunk); s.flush()
        t1, ack = time.time(), None
        while time.time() - t1 < 15:
            if s.in_waiting:
                b = s.read(1)
                log.extend(b)
                if b == bytes([ACK]):
                    ack = True; break
                if b == bytes([NAK]):
                    ack = False; break
            else:
                time.sleep(0.002)
        if ack is None:
            print(f"[FAIL] block {seq} no ACK/NAK (log tail: {bytes(log[-120:])!r})")
            return 5
        if not ack:
            print(f"[FAIL] block {seq} NAK")
            return 6
        off += CHUNK; seq += 1
        if seq % 100 == 0:
            print(f"  {seq}/{padded//CHUNK} chunks ({time.time()-t_start:.1f}s)")
    print(f"[tx] transfer done in {time.time()-t_start:.1f}s")

    # ---- 等最终结果（OTA OK / OTA ERR）----
    t_end = time.time() + 10
    while time.time() < t_end:
        if s.in_waiting:
            log.extend(s.read(s.in_waiting))
        if b"OTA OK" in bytes(log) or b"OTA ERR" in bytes(log):
            break
        time.sleep(0.02)
    o = bytes(log).decode("latin1")
    # 打印最后一段（包含 OK/ERR）
    i = max(o.rfind("OTA OK"), o.rfind("OTA ERR"))
    print("=== result ===")
    print(o[i:i + 200] if i >= 0 else o[-300:])

    if "--commit" in flags and b"OTA OK" in bytes(log):
        # commit 后设备 RAM 自搬 + WDT 复位 → bootloader 起新固件 —— 连续读看
        s.write(b"ota commit\r\n"); s.flush()
        t_end = time.time() + 30
        while time.time() < t_end:
            if s.in_waiting:
                log.extend(s.read(s.in_waiting))
            else:
                time.sleep(0.05)
        print("=== after commit ===")
        print(bytes(log).decode("latin1")[-500:])

    s.close()
    return 0 if b"OTA OK" in bytes(log) else 7


if __name__ == "__main__":
    sys.exit(main())
