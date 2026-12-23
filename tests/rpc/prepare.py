"""Prepare an isolated Paozhu RPC source tree, or update only its RPC production files."""

import argparse
import filecmp
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from zipfile import ZipFile


ROOT = Path(__file__).resolve().parents[2]
HANDLER = "controller/src/test_rpc_handle.cpp"


def sync_rpc(tree):
    framework = ROOT / "vendor/httpserver"
    sources = [ROOT / HANDLER, framework / "src/rpc_response.cpp"]
    for stem in ("http_rpcclient", "rpc_parse", "client_context", "server"):
        sources.extend((framework / f"src/{stem}.cpp", framework / f"include/{stem}.h"))
    # Private RPC headers can be introduced next to either the .cpp or the public header.
    for folder in (framework / "src", framework / "include"):
        sources.extend(p for p in folder.glob("*rpc*.h*") if p.suffix in (".h", ".hpp"))
    for source in dict.fromkeys(sources):
        target = tree / source.relative_to(ROOT)
        if target.resolve() != target:
            raise SystemExit(f"Refusing to overwrite a redirected path: {target}")
        if not target.exists() or not filecmp.cmp(source, target, shallow=False):
            shutil.copyfile(source, target)


def prepare(tree, ref):
    bash = "bash"
    if os.name == "nt":
        # Do not let the Windows WSL launcher or Windows find.exe handle the trim.
        exec_path = subprocess.check_output(["git", "--exec-path"], cwd=ROOT, text=True).strip()
        git_root = Path(exec_path).parents[2]
        bash = git_root / "bin/bash.exe"
        os.environ["PATH"] = str(git_root / "usr/bin") + os.pathsep + os.environ["PATH"]

    commit = subprocess.check_output(
        ["git", "rev-parse", "--verify", "--end-of-options", f"{ref}^{{commit}}"], cwd=ROOT, text=True
    ).strip()
    tree.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryFile(dir=tree) as archive:
        subprocess.run(
            ["git", "-c", "core.autocrlf=false", "archive", "--format=zip", "-0", commit],
            cwd=ROOT, stdout=archive, check=True,
        )
        with ZipFile(archive) as snapshot:
            snapshot.extractall(tree)
            subprocess.run([bash, "mini_project.sh"], cwd=tree, check=True)
            snapshot.extract(HANDLER, tree)
    shutil.copyfile(Path(__file__).with_name("rpc_bench_echo.cpp"), tree / "controller/src/rpc_bench_echo.cpp")
    with ZipFile(tree / "asio.zip") as asio:
        asio.extractall(tree)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dest", type=Path, help="new source directory under this checkout's build/")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--ref", help="archive this revision instead of overlaying current RPC sources on HEAD")
    mode.add_argument("--refresh", action="store_true", help="sync current RPC changes into an existing prepared tree")
    args = parser.parse_args()

    tree = args.dest.resolve()
    if ROOT / "build" not in tree.parents:
        parser.error("DEST must be inside this checkout's build/ directory")
    marker = tree / ".paozhu-rpc"
    if args.refresh:
        if not marker.is_file() or marker.read_text(encoding="utf-8") != str(tree) or not (tree / "mini_project.sh.bak").is_file():
            parser.error("--refresh requires a trimmed source tree created here by prepare.py")
        sync_rpc(tree)
    else:
        if tree.exists() or args.dest.is_symlink():
            parser.error("DEST already exists; choose a new directory or use --refresh")
        prepare(tree, args.ref or "HEAD")
        if args.ref is None:
            sync_rpc(tree)
        marker.write_text(str(tree), encoding="utf-8")
    print(tree)


if __name__ == "__main__":
    main()
