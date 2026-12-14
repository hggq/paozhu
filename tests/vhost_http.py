"""Run with python tests/vhost_http.py path/to/foreground/paozhu [--baseline]."""

import argparse
from http.client import HTTPConnection
from pathlib import Path
import socket
import subprocess
import tempfile
import time


ORIGIN = "https://client.test"
SITES = """
[www.example.test]
wwwpath = {root}/main/
[second.test]
wwwpath = {root}/second/
cors_credentials = 0
[empty.test]
wwwpath =
cors_domain =
"""


EXPECTED = {
    "www.example.test": (b"main", ORIGIN, "true"),
    "second.test": (b"second", ORIGIN, None),
    "empty.test": (b"default", None, None),
    "other.test": (b"default", ORIGIN, "true"),
}


def request(port, host, method):
    conn = HTTPConnection("127.0.0.1", port, timeout=5)
    try:
        conn.request(method, "/probe.txt", headers={
            "Host": host, "Origin": ORIGIN, "Access-Control-Request-Method": "GET",
        })
        response = conn.getresponse()
        body = response.read()
        if response.status != 200:
            raise AssertionError((host, method, response.status, body))
        if method == "GET":
            return body
        return (response.getheader("Access-Control-Allow-Origin"),
                response.getheader("Access-Control-Allow-Credentials"))
    finally:
        conn.close()


def run(binary, root, server, vhost, failure=False):
    conf = root / "custom"
    port = free_port()
    server = server.replace("{port}", str(port))
    (conf / "server.conf").write_bytes(server.encode())
    if vhost is not None:
        (conf / "vhost.conf").write_bytes(vhost.encode())
    with subprocess.Popen([binary, conf], cwd=root, stdout=subprocess.DEVNULL,
                          stderr=subprocess.PIPE) as proc:
        try:
            if failure:
                error = proc.communicate(timeout=10)[1]
                if proc.returncode == 0 or b"vhost.conf" not in error:
                    raise AssertionError((proc.returncode, error))
                return
            deadline = time.monotonic() + 15
            while proc.poll() is None:
                try:
                    with socket.create_connection(("127.0.0.1", port), timeout=1):
                        break
                except ConnectionRefusedError:
                    if time.monotonic() >= deadline:
                        raise
                    time.sleep(0.1)
            else:
                raise RuntimeError(proc.stderr.read())
            return {host: (request(port, host, "GET"), *request(port, host, "OPTIONS"))
                    for host in EXPECTED}
        finally:
            if proc.poll() is None:
                proc.terminate()
            proc.wait()


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    with tempfile.TemporaryDirectory(dir=".") as tmp:
        root = Path(tmp).resolve()
        (root / "custom").mkdir()
        for name in ("default", "main", "second"):
            (root / name).mkdir()
            (root / name / "probe.txt").write_bytes(name.encode())
        sites = SITES.format(root=root.as_posix())
        defaults = f"""[default]
httpport = {{port}}
httpsport = {free_port()}
bmcport = {free_port()}
mainhost = www.example.test
wwwpath = {root.as_posix()}/default/
temppath = ./temp
logpath = ./log
static_file_enable = 1
cors_domain = {ORIGIN}
cors_credentials = 1
"""
        single = run(binary, root, defaults + sites, None)
        if single != EXPECTED:
            raise AssertionError(single)
        print(single)
        if not args.baseline:
            for server, vhost in [(defaults + sites, ""), (defaults, sites)]:
                actual = run(binary, root, server, vhost)
                if actual != single:
                    raise AssertionError(actual)
            run(binary, root, defaults + sites, sites, failure=True)
            run(binary, root, defaults, defaults, failure=True)
            path = root / "custom" / "vhost.conf"
            path.unlink()
            path.mkdir()
            run(binary, root, defaults, None, failure=True)
            print("PASS single, empty, split, duplicate, misplaced default, unreadable")
