"""Run from the repository root with a config probe and optionally a pre-split probe.

MSVC Developer Prompt (Asio and OpenSSL on INCLUDE, LIB and PATH):
cl /std:c++20 /utf-8 /EHsc /MD /Gy /Gw /bigobj /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0601 /Ivendor/httpserver/include /Icommon /Iinclude /I. /Iviewsrc/include /Iorm /Imodels tests/vhost/config.cpp vendor/httpserver/src/serverconfig.cpp vendor/httpserver/src/server_localvar.cpp vendor/httpserver/src/func.cpp vendor/httpserver/src/datetime.cpp /Febuild/config.exe /link /OPT:REF ws2_32.lib libssl.lib libcrypto.lib
python tests/vhost/compare.py build/config.exe [build/old-config.exe]
"""

import argparse
from pathlib import Path
import shlex
import subprocess
import tempfile


def run(binary, path, error=False):
    result = subprocess.run([binary, path.as_posix()], capture_output=True)
    if error:
        if result.returncode != 1 or b"vhost.conf" not in result.stderr:
            raise AssertionError(result)
    else:
        result.check_returncode()
    return result.stdout


def compare(binary, baseline, directory, defaults, hosts):
    server = directory / "server.conf"
    vhost = directory / "vhost.conf"
    server.write_bytes(defaults + b"\n" + hosts)
    expected = run(baseline, server)
    if run(binary, server) != expected:
        raise AssertionError("Single file changed")
    vhost.write_bytes(b"")
    if run(binary, server) != expected:
        raise AssertionError("Empty sibling changed the sites")
    server.write_bytes(defaults)
    vhost.write_bytes(hosts)
    for path in (server, directory):
        actual = run(binary, path)
        if actual != expected:
            raise AssertionError((path, expected, actual))

    server.write_bytes(defaults + b"\n" + hosts)
    run(binary, server, error=True)
    vhost.write_bytes(b"[default]\nmainhost=wrong.example\n")
    run(binary, server, error=True)
    vhost.unlink()
    vhost.mkdir()
    run(binary, server, error=True)
    vhost.rmdir()
    return [shlex.split(line.decode()) for line in expected.splitlines()[1:]]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("baseline", nargs="?", type=Path)
    args = parser.parse_args()
    defaults = Path("conf/server.conf").read_text(encoding="utf-8").encode()
    hosts = Path("conf/vhost.conf").read_text(encoding="utf-8").encode()
    with tempfile.TemporaryDirectory(dir=".") as name:
        inputs = args.binary.resolve(), (args.baseline or args.binary).resolve(), Path(name)
        sites = compare(*inputs, defaults, hosts)
        if not any(row[1] != "0" and row[6] == "https://www.hggq.com" for row in sites):
            raise AssertionError(sites)
        sites = compare(*inputs, b"""[default]
mainhost=inherit.example
wwwpath=./www/default
cors_domain=www.hggq.com
cors_credentials=1
""", b"""[inherit.example]
wwwpath=./www/default
[zero.example]
wwwpath=./www/default
cors_domain=
cors_credentials=0
themes=blue
themes_url=/blue/
acme_auto=1
""")
        by_name = {row[0]: row for row in sites[1:]}
        inherited = by_name["inherit.example"]
        cleared = by_name["zero.example"]
        if inherited[6] != "https://www.hggq.com" or inherited[-2] != "1":
            raise AssertionError(inherited)
        if cleared[6:9] != ["", "blue", "/blue/"] or cleared[-2:] != ["0", "1"]:
            raise AssertionError(cleared)
    print("PASS: sample, inheritance, empty and zero overrides, paths and errors")


if __name__ == "__main__":
    main()
