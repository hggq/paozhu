#!/usr/bin/env python3
"""Small HTTP/1.1 pipelining load generator.

Usage:
    python3 Benchmark/http1_pipeline.py --host 127.0.0.1 --port 8888 \
        --connections 16 --pipeline 32 --duration 5

The script keeps one TCP connection per worker, puts ``pipeline`` requests on
the wire at a time, and reads the responses back in order.  It deliberately
does not use an HTTP client library: the point is to exercise the server's
pipelined request/response path without a client-side connection pool or
request scheduler.

The response parser understands ``Content-Length`` and chunked responses and
does not require keep-alive headers to stay on the same socket.  It reports
completed requests per second after a short warm-up (``--warmup`` seconds).
"""

from __future__ import annotations

import argparse
import socket
import threading
import time
from dataclasses import dataclass


@dataclass
class Stats:
    requests: int = 0
    errors: int = 0
    bytes_read: int = 0


def _read_until(sock: socket.socket, buf: bytearray, marker: bytes, stats: Stats) -> bool:
    while marker not in buf:
        try:
            chunk = sock.recv(65536)
        except OSError:
            return False
        if not chunk:
            return False
        buf.extend(chunk)
        stats.bytes_read += len(chunk)
    return True


def _read_response(sock: socket.socket, buf: bytearray, stats: Stats) -> bool:
    """Read one response, leaving any bytes after it in *buf*."""
    if not _read_until(sock, buf, b"\r\n\r\n", stats):
        return False
    header_end = buf.index(b"\r\n\r\n") + 4
    header = bytes(buf[:header_end])
    del buf[:header_end]

    status_line = header.split(b"\r\n", 1)[0]
    parts = status_line.split(b" ", 2)
    if len(parts) < 2 or not parts[1].isdigit() or not (200 <= int(parts[1]) < 300):
        return False

    content_length = 0
    chunked = False
    for line in header.split(b"\r\n")[1:]:
        name, sep, value = line.partition(b":")
        if not sep:
            continue
        if name.strip().lower() == b"content-length":
            try:
                content_length = int(value.strip())
            except ValueError:
                return False
        elif name.strip().lower() == b"transfer-encoding" and b"chunked" in value.lower():
            chunked = True

    if chunked:
        while True:
            if not _read_until(sock, buf, b"\r\n", stats):
                return False
            line_end = buf.index(b"\r\n")
            size_line = bytes(buf[:line_end]).split(b";", 1)[0]
            del buf[: line_end + 2]
            try:
                size = int(size_line, 16)
            except ValueError:
                return False
            if size == 0:
                # final CRLF after the zero chunk
                if not _read_until(sock, buf, b"\r\n", stats):
                    return False
                del buf[: buf.index(b"\r\n") + 2]
                return True
            while len(buf) < size + 2:
                try:
                    chunk = sock.recv(65536)
                except OSError:
                    return False
                if not chunk:
                    return False
                buf.extend(chunk)
                stats.bytes_read += len(chunk)
            del buf[: size + 2]
    else:
        while len(buf) < content_length:
            try:
                chunk = sock.recv(65536)
            except OSError:
                return False
            if not chunk:
                return False
            buf.extend(chunk)
            stats.bytes_read += len(chunk)
        del buf[:content_length]
    return True


def _worker(args: argparse.Namespace, stop: threading.Event, stats: Stats) -> None:
    request = (
        f"GET {args.path} HTTP/1.1\r\n"
        f"Host: {args.host}\r\n"
        "Connection: keep-alive\r\n"
        "Accept: */*\r\n"
        "\r\n"
    ).encode()
    buf = bytearray()
    try:
        sock = socket.create_connection((args.host, args.port), timeout=args.timeout)
        sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        sock.settimeout(args.timeout)
    except OSError:
        stats.errors += 1
        return

    try:
        while not stop.is_set():
            try:
                sock.sendall(request * args.pipeline)
            except OSError:
                if not stop.is_set():
                    stats.errors += 1
                return
            for _ in range(args.pipeline):
                if not _read_response(sock, buf, stats):
                    # A connection closed by the stop event is not a server
                    # error; only count a failed read while the run is active.
                    if not stop.is_set():
                        stats.errors += 1
                    return
                stats.requests += 1
    finally:
        try:
            sock.close()
        except OSError:
            pass


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=8888)
    parser.add_argument("--path", default="/baseline11?a=1&b=2")
    parser.add_argument("--connections", type=int, default=16)
    parser.add_argument("--pipeline", type=int, default=32)
    parser.add_argument("--duration", type=float, default=5.0)
    parser.add_argument("--warmup", type=float, default=1.0)
    parser.add_argument("--timeout", type=float, default=5.0)
    args = parser.parse_args()

    stats = Stats()
    stop = threading.Event()
    workers = [
        threading.Thread(target=_worker, args=(args, stop, stats), daemon=True)
        for _ in range(args.connections)
    ]
    for worker in workers:
        worker.start()

    time.sleep(args.warmup)
    begin_requests = stats.requests
    begin = time.perf_counter()
    time.sleep(args.duration)
    stop.set()
    elapsed = time.perf_counter() - begin
    for worker in workers:
        worker.join(timeout=args.timeout + 1.0)

    completed = stats.requests - begin_requests
    rate = completed / elapsed if elapsed > 0 else 0.0
    print(f"requests: {completed} in {elapsed:.3f}s")
    print(f"rate:     {rate:,.0f} req/s")
    print(f"errors:   {stats.errors}")
    print(f"read:     {stats.bytes_read / (1024 * 1024):.1f} MiB")
    return 0 if stats.errors == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
