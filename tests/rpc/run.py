#!/usr/bin/env python3
"""Run the native RPC checks or benchmark against a private instance (OpenSSL 3, psutil >= 6)."""

import argparse
from contextlib import contextmanager
from itertools import product
import json
import os
from pathlib import Path
import queue
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time

import psutil


ROOT = Path(__file__).resolve().parents[2]
PROTOCOLS = ("http", "https")
MODES = ("fresh", "reuse", "async", "async-reuse", "proto-new", "proto-reuse", "proto-gather")


def arguments():
    def csv(text):
        return [s.strip() for s in text.split(",")]

    def numbers(text):
        return list(map(int, csv(text)))

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True, type=Path)
    parser.add_argument("--bench", type=Path)
    parser.add_argument("--checks", type=Path)
    parser.add_argument("--host", choices=("127.0.0.1", "localhost"), default="127.0.0.1")
    parser.add_argument("--modes", type=csv, default="fresh,async", help=", ".join(MODES))
    parser.add_argument("--sizes", type=numbers, default="64,16384,131072")
    parser.add_argument("--workers", type=numbers, default="1,4")
    parser.add_argument("--count", type=int, default=256)
    parser.add_argument("--warmup", type=int, default=32)
    parser.add_argument("--repeat", type=int, default=1)
    parser.add_argument("--protocols", type=csv, default="http,https", help="benchmark protocols; checks always run both")
    parser.add_argument("--timeout", type=int, default=180, help="seconds per benchmark or check invocation")
    parser.add_argument("--out", type=Path, help="JSONL results (required with --bench)")
    args = parser.parse_args()
    if not (args.bench or args.checks):
        parser.error("provide --bench, --checks or both")
    if args.bench and not args.out:
        parser.error("--bench requires --out")
    if set(args.modes).difference(MODES) or set(args.protocols).difference(PROTOCOLS):
        parser.error("invalid --modes or --protocols")
    if min(args.count, args.repeat, args.timeout, *args.workers) < 1 or min(args.warmup, *args.sizes) < 0:
        parser.error("only --sizes and --warmup may be zero; negative values are invalid")
    for key in ("server", "checks", "bench"):
        executable = getattr(args, key)
        if executable:
            setattr(args, key, executable.resolve(strict=True))
    return args


def configure(work, host):
    conf = work / "conf"
    for directory in (conf, work / "temp", work / "log", work / "www/default"):
        directory.mkdir(parents=True, mode=0o700)
    shutil.copyfile(ROOT / "conf/dh4096.pem", conf / "dh4096.pem")
    (conf / "openssl.cnf").write_text("""[req]
prompt = no
distinguished_name = dn
[dn]
CN = localhost
[ca]
basicConstraints = critical,CA:TRUE,pathlen:0
keyUsage = critical,keyCertSign,cRLSign
subjectKeyIdentifier = hash
[server]
basicConstraints = critical,CA:FALSE
keyUsage = critical,digitalSignature,keyEncipherment
extendedKeyUsage = serverAuth
subjectAltName = DNS:localhost,IP:127.0.0.1
authorityKeyIdentifier = keyid:always
subjectKeyIdentifier = hash
""", encoding="ascii", newline="\n")
    env = dict(os.environ, OPENSSL_CONF=(conf / "openssl.cnf").as_posix(), SSL_CERT_FILE=(conf / "ca.pem").as_posix())
    env.pop("RPC_BENCH_PHASES", None)
    for name, subject, issuer in (("ca", "RPC test CA", []), ("server", "localhost", ["-CA", "ca.pem", "-CAkey", "ca.key"])):
        command = ["openssl", "req", "-config", "openssl.cnf", "-newkey", "rsa:2048", "-noenc", "-x509",
                   "-days", "2", "-sha256", "-subj", f"/CN={subject}", "-extensions", name,
                   "-keyout", f"{name}.key", "-out", f"{name}.pem", *issuer]
        result = subprocess.run(command, cwd=conf, env=env, stderr=subprocess.PIPE, timeout=30)
        if result.returncode:
            raise RuntimeError(result.stderr.decode(errors="replace"))

    dual = host == "localhost" and socket.has_dualstack_ipv6()
    family = socket.AF_INET6 if dual else socket.AF_INET
    with socket.socket(family) as plain, socket.socket(family) as secure:
        ports = {}
        for protocol, sock in zip(PROTOCOLS, (plain, secure)):
            if dual:
                sock.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
            sock.bind(("", 0))
            ports[protocol] = sock.getsockname()[1]
        # The server reads in binary mode and treats only LF as a line ending.
        config = conf / "server.conf"
        config.write_text(f"""[default]
httpport = {ports['http']}
httpsport = {ports['https']}
mainhost = {host}
ip6_listen_enable = {int(dual)}
certificate_chain_file = server.pem
private_key_file = server.key
chain_crt_file = server.pem
tmp_dh_file = dh4096.pem
serverpath = ./
wwwpath = ./www/default/
temppath = ./temp/
logpath = ./log/
socket_accept_num = 1
cothreadnum = 4
ioc_thread_num = 4
per_ioc_thread_num = 1
session_type = 1
http2_enable = 0
log_enable = 0
http_watch_open = 0
debug_enable = 0
deamon_enable = 0
rate_limit_status = 0
acme_auto = 0
""", encoding="ascii", newline="\n")
    return config, ports, env


@contextmanager
def child(command, **options):
    with subprocess.Popen(command, **options) as process:
        try:
            yield process
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def wait_listeners(process, server, ports):
    deadline = time.monotonic() + 20
    while process.poll() is None:
        listening = {c.laddr.port for c in server.net_connections(kind="tcp") if c.status == psutil.CONN_LISTEN}
        if listening.issuperset(ports.values()):
            return
        if time.monotonic() >= deadline:
            raise TimeoutError(f"server did not listen on {ports}")
        time.sleep(0.05)
    raise RuntimeError(f"server exited during startup: {process.returncode}")


def cpu_ms(process):
    usage = process.cpu_times()
    return (usage.user + usage.system) * 1000


def collect(proc, server, port, args, out, case):
    # Windows pipes cannot be polled with select. One reader feeds both timed waits and RSS sampling.
    lines = queue.Queue()

    def read_output():
        for line in proc.stdout:
            if line.lstrip().startswith(b"{"):
                lines.put(line)
            else:
                print(line.decode(errors="replace"), end="", file=sys.stderr)
        lines.put(None)

    threading.Thread(target=read_output, daemon=True).start()
    deadline = time.monotonic() + args.timeout
    client = psutil.Process(proc.pid)

    def receive(phase, sample=None):
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise subprocess.TimeoutExpired(proc.args, args.timeout)
            try:
                line = lines.get(timeout=min(remaining, 0.01) if sample else remaining)
                break
            except queue.Empty:
                if sample:
                    sample()
        if line is None and phase is None:
            return
        if line is None:
            raise RuntimeError(f"{proc.args} exited before {phase}")
        row = json.loads(line)
        if row["phase"] != phase:
            raise RuntimeError(f"expected {phase}, got {row}")
        return row

    def acknowledge():
        proc.stdin.write(b"\n")
        proc.stdin.flush()

    failed = False
    for phase, attempts in (("cold", case["workers"]), ("steady", args.count)):
        receive("begin-" + phase)
        client_peak = server_peak = 0

        def sample():
            nonlocal client_peak, server_peak
            client_peak = max(client_peak, client.memory_info().rss)
            server_peak = max(server_peak, server.memory_info().rss)

        # Native workers wait at both boundaries. Exclude warm-up, socket census and process teardown.
        sample()
        start = cpu_ms(server)
        acknowledge()
        row = receive(phase, sample)
        row["server_cpu_ms"] = cpu_ms(server) - start
        sample()
        row["client_rss_peak_bytes"] = client_peak
        row["server_rss_peak_bytes"] = server_peak
        row["server_established_after"] = sum(c.laddr.port == port and c.status == psutil.CONN_ESTABLISHED
                                              for c in server.net_connections(kind="tcp"))
        if any(row[key] != case[key] for key in ("mode", "workers", "bytes")) or row["attempts"] != attempts:
            raise RuntimeError(f"unexpected benchmark result for {case}: {row}")
        failed |= row["errors"] != 0 or row["ok"] != attempts
        row.update(case)
        print(json.dumps(row, allow_nan=False), file=out, flush=True)
        acknowledge()

    receive(None)
    code = proc.wait(timeout=max(0, deadline - time.monotonic()))
    if code or failed:
        raise RuntimeError(f"benchmark failed: {proc.args}, exit={code}")


def run(args, work):
    config, ports, env = configure(work, args.host)
    urls = {proto: f"{proto}://{args.host}:{port}/rpc_bench_echo" for proto, port in ports.items()}
    with child([args.server, config.as_posix()], cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=sys.stderr) as process:
        server = psutil.Process(process.pid)
        wait_listeners(process, server, ports)
        # Listening alone is not readiness: verify the route, binary body, headers and TLS via native RPC.
        for proto in PROTOCOLS if args.checks else args.protocols:
            command = [args.checks, urls[proto]] if args.checks else [args.bench, urls[proto], "fresh", "64", "1", "1", "0"]
            subprocess.run(command, cwd=work, env=env, check=True, timeout=args.timeout, stdout=sys.stderr)
        if args.checks:
            import faults
            faults.run(args.checks, f"http://127.0.0.1:{ports['http']}/rpc_bench_echo", env)
        if args.bench:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            env["RPC_BENCH_PHASES"] = "1"
            matrix = product(range(1, args.repeat + 1), args.protocols, args.sizes, args.workers, args.modes)
            with args.out.open("w", encoding="utf-8") as out:
                for repeat, protocol, size, workers, mode in matrix:
                    case = dict(protocol=protocol, host=args.host, repeat=repeat, mode=mode,
                                bytes=size, workers=workers, warmup=args.warmup)
                    command = [args.bench, urls[protocol], mode, str(size), str(workers), str(args.count), str(args.warmup)]
                    with child(command, cwd=work, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
                        collect(proc, server, ports[protocol], args, out, case)
        if process.poll() is not None:
            raise RuntimeError(f"server exited unexpectedly: {process.returncode}")


if __name__ == "__main__":
    args = arguments()
    if os.name == "posix":
        os.umask(0o077)
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build, prefix="rpc-") as directory:
        run(args, Path(directory))
