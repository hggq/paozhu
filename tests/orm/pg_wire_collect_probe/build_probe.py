import json
import os
import shlex
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(HERE)))
BUILD = os.path.join(ROOT, os.environ.get("PROBE_BUILD_DIR", "build-stringview"))
OUT = os.path.join(ROOT, "temp/pg_wire_collect_probe")
SRC = os.path.join(HERE, "wire_collect_probe.cpp")
OBJ = os.path.join(OUT, "wire_collect_probe.o")
BIN = os.path.join(OUT, "wire_collect_probe")

os.makedirs(OUT, exist_ok=True)
db = json.load(open(os.path.join(BUILD, "compile_commands.json")))
test_entry = next((e for e in db if e["file"].endswith("tests/test_wire_buffer_pool.cpp")), None)
entry = test_entry or next(e for e in db if e["file"].endswith("vendor/httpserver/src/server.cpp"))
source_suffix = "tests/test_wire_buffer_pool.cpp" if test_entry else "vendor/httpserver/src/server.cpp"
cmd = shlex.split(entry["command"])
i = cmd.index("-o")
del cmd[i : i + 2]
cmd = [c for c in cmd if c != "-c" and not c.endswith(source_suffix)]
print("COMPILE", flush=True)
subprocess.run(cmd + ["-c", SRC, "-o", OBJ], cwd=entry["directory"], check=True)

test_link_path = os.path.join(BUILD, "tests/CMakeFiles/test_wire_buffer_pool.dir/link.txt")
if os.path.exists(test_link_path):
    link = shlex.split(open(test_link_path).read())
    oi = link.index("-o")
    link[oi + 1] = BIN
    test_obj = next(p for p in link if p.endswith("/test_wire_buffer_pool.cpp.o"))
    link = [OBJ if p == test_obj else p for p in link]
    link_cwd = os.path.join(BUILD, "tests")
    print("LINK orm-test", flush=True)
else:
    link = shlex.split(open(os.path.join(BUILD, "CMakeFiles/paozhu.dir/link.txt")).read())
    oi = link.index("-o")
    assert link[oi + 1].endswith("bin/paozhu"), link[oi + 1]
    link[oi + 1] = BIN
    main_obj = next((p for p in link
                     if p.endswith("/main_dev.cpp.o")
                     or p.endswith("/main_daemon.cpp.o")), None)
    assert main_obj is not None, "server main object missing from link line"
    link = [OBJ if p == main_obj else p for p in link]
    link_cwd = BUILD
    print("LINK server", flush=True)
subprocess.run(link, cwd=link_cwd, check=True)
print("BUILT", BIN, flush=True)
