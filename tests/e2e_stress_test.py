#!/usr/bin/env python3
"""i.MX6ULL 边缘网关 V1 端到端集成与异常压测脚本"""

import concurrent.futures
import socket
import struct
import sys
import time

HOST = "127.0.0.1"
PORT = 9000
MAGIC = 0xAA55
VERSION = 0x01


def crc16_modbus(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            if crc & 1:
                crc = (crc >> 1) ^ 0xA001
            else:
                crc >>= 1
    return crc


def encode_frame(cmd: int, seq: int, payload: bytes = b"") -> bytes:
    header = struct.pack(">HBBHH", MAGIC, VERSION, cmd, seq, len(payload))
    body = header + payload
    crc = crc16_modbus(body)
    return body + struct.pack(">H", crc)


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("Server closed connection unexpectedly")
        buf.extend(chunk)
    return bytes(buf)


def recv_frame(sock: socket.socket):
    header = recv_exact(sock, 8)
    magic, ver, cmd, seq, plen = struct.unpack(">HBBHH", header)
    assert magic == MAGIC, f"Bad magic: {magic:#x}"
    assert ver == VERSION, f"Bad version: {ver}"
    payload = recv_exact(sock, plen) if plen > 0 else b""
    (crc_recv,) = struct.unpack(">H", recv_exact(sock, 2))
    crc_calc = crc16_modbus(header + payload)
    assert crc_recv == crc_calc, f"CRC mismatch: {crc_recv:#x} != {crc_calc:#x}"
    return cmd, seq, payload


def connect() -> socket.socket:
    s = socket.create_connection((HOST, PORT), timeout=5.0)
    s.settimeout(5.0)
    return s


def test_basic_commands():
    print("[E2E 1] 4 条业务命令 + 未知命令 + 非法参数...")
    with connect() as s:
        # 1. 心跳 0x01
        s.sendall(encode_frame(0x01, 1))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x81 and seq == 1 and len(payload) == 5 and payload[0] == 0x00
        (uptime,) = struct.unpack(">I", payload[1:5])
        assert uptime > 0

        # 2. 系统状态 0x02
        s.sendall(encode_frame(0x02, 2))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x82 and seq == 2 and len(payload) == 13 and payload[0] == 0x00
        cpu_temp, mem_total, mem_avail = struct.unpack(">iII", payload[1:13])
        assert mem_total > 0 and mem_avail > 0

        # 3. LED 控制 0x03（正常 + 参数错误）
        s.sendall(encode_frame(0x03, 3, bytes([0, 1])))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x83 and seq == 3 and payload == bytes([0x00, 0, 1])

        s.sendall(encode_frame(0x03, 4, bytes([0])))  # 参数长度非法
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x83 and seq == 4 and payload == bytes([0x02])

        # 4. 网关统计 0x04
        s.sendall(encode_frame(0x04, 5))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x84 and seq == 5 and len(payload) == 11 and payload[0] == 0x00
        active_conns, rx_frames, crc_errs = struct.unpack(">HII", payload[1:11])
        assert active_conns >= 1 and rx_frames >= 5

        # 5. 未知命令 0x7E
        s.sendall(encode_frame(0x7E, 6))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0xFE and seq == 6 and payload == bytes([0x01])
    print("  -> PASSED!")


def test_sticky_half_corrupt():
    print("[E2E 2] 5 帧粘包 + 逐字节半包 + 脏数据/CRC 篡改重同步...")
    with connect() as s:
        # 5 帧粘包
        sticky = b"".join(encode_frame(0x01, 100 + i) for i in range(5))
        s.sendall(sticky)
        seqs = {recv_frame(s)[1] for _ in range(5)}
        assert seqs == {100, 101, 102, 103, 104}

        # 逐字节半包
        half = encode_frame(0x01, 200)
        for b in half:
            s.sendall(bytes([b]))
            time.sleep(0.001)
        assert recv_frame(s)[1] == 200

        # 脏字节 + 坏 CRC + 正常帧
        bad = bytearray(encode_frame(0x01, 201))
        bad[-1] ^= 0xFF
        good = encode_frame(0x01, 202)
        s.sendall(b"\x99\xAA\x00\x55" + bytes(bad) + good)
        assert recv_frame(s)[1] == 202
    print("  -> PASSED!")


def test_concurrency_and_abrupt_disconnect():
    print("[E2E 3] 20 客户端并发 (1000 帧) + 突然强断连接 (测 SIGPIPE)...")

    def worker(cid: int):
        with connect() as s:
            for i in range(50):
                seq = cid * 100 + i + 1
                s.sendall(encode_frame(0x01, seq))
                cmd, rseq, payload = recv_frame(s)
                assert cmd == 0x81 and rseq == seq and payload[0] == 0x00

    with concurrent.futures.ThreadPoolExecutor(max_workers=20) as ex:
        futs = [ex.submit(worker, c) for c in range(20)]
        for f in futs:
            f.result()

    # 突然强断：发完请求不读响应立刻 RST 关闭，验证服务端不崩
    for _ in range(10):
        s = connect()
        s.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        s.sendall(encode_frame(0x01, 999))
        s.close()

    time.sleep(0.2)
    # 确认网关依然活蹦乱跳
    with connect() as s:
        s.sendall(encode_frame(0x01, 8888))
        cmd, seq, payload = recv_frame(s)
        assert cmd == 0x81 and seq == 8888 and payload[0] == 0x00
    print("  -> PASSED!")


if __name__ == "__main__":
    test_basic_commands()
    test_sticky_half_corrupt()
    test_concurrency_and_abrupt_disconnect()
    print("\n=== ALL E2E PYTHON STRESS TESTS PASSED! ===")
