#!/usr/bin/env python3
"""跨语言写入器自检：各语言读 conformance/sample.sgpk 再写回，C++ 校验语义一致。

    python -B tools/check_writers.py

可用语言按本机工具链自动探测（python / node；rust 需要 SGPK_RUST_BIN 指定已编译的 sgpk_ffi.exe）。
"""

from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SAMPLE = ROOT / "conformance" / "sample.sgpk"
VERIFY = ROOT / "build" / "windows" / "x64" / "release" / "sgpk_verify.exe"
OUT = ROOT / "build" / "writers"


def verify(path: Path) -> list[str]:
    result = subprocess.run([str(VERIFY), str(path)], capture_output=True, text=True, check=True)
    return [line.strip() for line in result.stdout.splitlines() if line.strip()]


def run(name: str, command: list[str]) -> bool:
    target = OUT / f"{name}.sgpk"
    print(f"[..] {name}: {' '.join(command)}")
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    if result.returncode != 0:
        print(f"[FAIL] {name}: exit {result.returncode}\n{result.stdout}\n{result.stderr}")
        return False
    if not target.exists():
        print(f"[FAIL] {name}: output missing {target}")
        return False
    return True


def main() -> int:
    if not VERIFY.exists():
        print(f"[FAIL] 缺少 {VERIFY}，先运行 xmake -y")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)
    baseline = verify(SAMPLE)
    print("[ok] baseline:")
    for line in baseline:
        print("   " + line)

    writers: list[tuple[str, list[str]]] = []
    if shutil.which("python") or shutil.which("python3"):
        writers.append(("python", [sys.executable, "-B", "reference/python/sgpk_writer.py",
                                    str(SAMPLE), str(OUT / "python.sgpk")]))
    if shutil.which("node"):
        writers.append(("js", ["node", "reference/js/sgpk_writer.mjs",
                               str(SAMPLE), str(OUT / "js.sgpk")]))
    rust_bin = os.environ.get("SGPK_RUST_BIN")
    if rust_bin and Path(rust_bin).exists():
        writers.append(("rust", [rust_bin, str(ROOT / "conformance"),
                                 str(OUT / "rust.sgpk")]))
    else:
        print("[skip] rust: 设置 SGPK_RUST_BIN 指向已编译的 sgpk_ffi.exe 可加入测试")
    if shutil.which("go"):
        print("[skip] go: 参考写入器已就绪，但 go 工具链/测试入口未接入本脚本")
    else:
        print("[skip] go: 本机无 go 工具链")

    failures = 0
    for name, command in writers:
        if not run(name, command):
            failures += 1
            continue
        lines = verify(OUT / f"{name}.sgpk")
        if lines == baseline:
            print(f"[ok] {name}: {len(lines)} structure(s) 语义一致")
        else:
            print(f"[FAIL] {name}: 语义不一致\n   want {baseline}\n   got  {lines}")
            failures += 1

    if failures:
        print(f"[FAIL] {failures} writer(s) failed")
        return 1
    print(f"[ok] {len(writers)} language writer(s) passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
