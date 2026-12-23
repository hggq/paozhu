"""Inject transport faults only after the real loopback RPC server has replied."""

from contextlib import contextmanager
import select
import socket
import subprocess
import time
from urllib.parse import urlsplit


# The shared timeout scanner marks and closes on successive four-second ticks.
_DEADLINE = 20


def _frame(stream):
    line = stream.readline()
    wire = bytearray(line)
    fields = {}
    size_field = None

    def take(count):
        data = stream.read(count)
        if len(data) != count:
            raise EOFError("incomplete RPC frame at proxy")
        wire.extend(data)
        return data

    while True:
        start = len(wire)
        if take(1) == b"\n":
            break
        while take(1) != b" ":
            pass
        key = bytes(wire[start:-1])
        value = take(int.from_bytes(take(2), "big"))
        if take(1) != b"\n" or key in fields:
            raise ValueError(f"invalid or repeated field {key!r}")
        fields[key] = value
        if key == b"size":
            size_field = slice(start, len(wire))
    if size_field is None:
        raise ValueError("real RPC frame had no size")
    body = take(int.from_bytes(fields[b"size"], "big"))
    return wire, line, fields, body, size_field


@contextmanager
def _connection(listener, upstream, seen):
    client, _ = listener.accept()
    with client, socket.create_connection(upstream, timeout=_DEADLINE) as server:
        client.settimeout(_DEADLINE)
        with client.makefile("rb") as requests, server.makefile("rb") as responses:
            def forward(fault=None):
                request, line, fields, body, _ = _frame(requests)
                rid = fields[b"rid"]
                if line != b"rpc /rpc_bench_echo\n" or not rid.isdigit() or rid in seen:
                    raise AssertionError(f"unexpected or replayed request: {line!r} rid={rid!r}")
                seen.add(rid)
                server.sendall(request)
                reply, status, headers, echoed, size = _frame(responses)
                if not (status.startswith(b"rpc 200 ") and headers[b"x-rid"] == rid
                        and headers[b"type"] == b"application/octet-stream"
                        and int(headers[b"x-port"]) == server.getsockname()[1] and echoed == body):
                    raise AssertionError(f"real server did not echo request {rid!r}")

                if fault in ("timeout", "timeout-sync"):
                    return  # Keep both sockets open until the client's shared scanner closes it.
                if fault == "delay":
                    time.sleep(0.1)
                elif fault == "drop":
                    client.shutdown(socket.SHUT_WR)
                    return
                elif fault == "disconnect":
                    client.sendall(reply[:-1])
                    client.shutdown(socket.SHUT_WR)
                    return
                elif fault == "extra":
                    reply.extend(b"rpc ")
                elif fault == "ambiguous":
                    del reply[size]
                client.sendall(reply)

            yield forward
            # Do not close the proxy first: the client must retire an unsafe connection itself.
            try:
                unexpected = requests.read(1)
            except ConnectionResetError:
                return
            if unexpected:
                raise AssertionError("client reused a damaged connection or replayed a request")


def run(checks_path, url, env):
    target = urlsplit(url)
    if (target.scheme != "http" or target.hostname != "127.0.0.1" or not target.port
            or target.path != "/rpc_bench_echo"):
        raise ValueError("faults require http://127.0.0.1:PORT/rpc_bench_echo")
    upstream = (target.hostname, target.port)
    seen = set()
    for kind in ("delay", "drop", "disconnect", "extra", "ambiguous", "timeout", "timeout-sync"):
        with socket.create_server(("127.0.0.1", 0)) as listener:
            listener.settimeout(_DEADLINE)
            proxy = f"http://127.0.0.1:{listener.getsockname()[1]}{target.path}"
            args = [str(checks_path), proxy, "fault", kind]
            with subprocess.Popen(args, env=env) as process:
                try:
                    with _connection(listener, upstream, seen) as forward:
                        forward()
                        forward(kind)
                        if kind == "delay":
                            forward()
                    if kind != "delay":
                        with _connection(listener, upstream, seen) as forward:
                            forward()
                    if process.wait(timeout=_DEADLINE):
                        raise subprocess.CalledProcessError(process.returncode, args)
                    if select.select([listener], [], [], 0)[0]:
                        raise AssertionError(f"unexpected additional connection after {kind}")
                finally:
                    if process.poll() is None:
                        process.kill()
