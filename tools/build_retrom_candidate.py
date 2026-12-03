#!/usr/bin/env python3
"""Build the fixed AliceSoft System 4 (xsystem4) Web ABI candidate and deterministic corresponding source archive."""
from __future__ import annotations

import gzip
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FONT_COMMIT = "a85815a42757630ce188fdad368c2dfc444d4773"
FONT_SHA = "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"
FONT_LICENSE_SHA = "1c05c68c34f9708415aada51f17e1b0092d2cea709bf4a94cd38114f9e73d7d9"
FORBIDDEN_DIALOG_RE = re.compile(
    r"(?:\bwindow\s*\.\s*|\bglobalThis\s*\.\s*|\bself\s*\.\s*|\b)(?:alert|confirm|prompt)\s*\("
)


def run(*args, **kwargs):
    return subprocess.run(args, cwd=ROOT, check=True, **kwargs)


def git(*args, cwd: Path = ROOT) -> str:
    if not (ROOT / ".git").exists():
        identity = json.loads((ROOT / ".retrom-source.json").read_text(encoding="utf-8"))
        dirty = identity["dirty"] or source_rows() != identity["rows"]
        return {
            ("branch", "--show-current"): identity["branch"],
            ("rev-parse", "HEAD"): identity["commit"],
            ("status", "--porcelain"): "modified source snapshot" if dirty else "",
        }[args]
    return subprocess.check_output(["git", *args], cwd=cwd).decode().strip()


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def sources() -> list[str]:
    if not (ROOT / ".git").exists():
        return json.loads((ROOT / ".retrom-source.json").read_text(encoding="utf-8"))["files"]
    raw = git("ls-files", "--cached", "--others", "--exclude-standard", "-z")
    files = set(raw.split("\0")) - {"", "subprojects/libsys4"}
    libsys4_dir = ROOT / "subprojects/libsys4"
    if libsys4_dir.is_dir() and (libsys4_dir / ".git").exists():
        sub_raw = git("ls-files", "--cached", "--others", "--exclude-standard", "-z", cwd=libsys4_dir)
        for item in sub_raw.split("\0"):
            if item:
                files.add(f"subprojects/libsys4/{item}")
    return sorted(files)


def source_rows() -> list[dict]:
    rows = {} if (ROOT / ".git").exists() else {
        r["path"]: r for r in json.loads((ROOT / ".retrom-source.json").read_text(encoding="utf-8"))["rows"]
    }
    for name in sources():
        path = ROOT / name
        if path.is_file():
            rows[name] = {
                "path": name,
                "mode": "100755" if path.stat().st_mode & 0o111 else "100644",
                "sha256": digest(path),
            }
        else:
            rows.pop(name, None)
    return [rows[name] for name in sorted(rows)]


def tree_digest() -> str:
    payload = json.dumps(source_rows(), sort_keys=True, separators=(",", ":"), ensure_ascii=False).encode()
    return hashlib.sha256(payload).hexdigest()


def find_existing_font(filename: str, expected_sha: str) -> Path | None:
    for parent in ROOT.parents:
        for rel in (
            "project/retrom-core/ethornell-rs/dist/retrom-inputs/font",
            "project/retrom-core/siglus_rs/dist/retrom-inputs/font",
            "project/retrom-core/yuris-kernel/dist/retrom-inputs/font",
        ):
            cand = parent / rel / filename
            if cand.is_file() and digest(cand) == expected_sha:
                return cand
    return None


def fetch_verified(url: str, path: Path, expected: str):
    path.parent.mkdir(parents=True, exist_ok=True)
    if not path.exists():
        existing = find_existing_font(path.name, expected)
        if existing is not None:
            shutil.copyfile(existing, path)
        else:
            with urllib.request.urlopen(url, timeout=60) as response:
                path.write_bytes(response.read())
    if digest(path) != expected:
        raise ValueError("XSYSTEM4_BUILD_INPUT_HASH_MISMATCH:" + path.name)


def resolve_emsdk_env() -> dict[str, str]:
    env = dict(os.environ)
    emsdk_root = env.get("EMSDK")
    if not emsdk_root:
        for parent in ROOT.parents:
            cand = parent / "tools/kirikiroid2-runtime-linux-x64/emsdk-6.0.9"
            if (cand / "upstream/emscripten/emcc").is_file():
                emsdk_root = str(cand)
                break
    if emsdk_root:
        emsdk_path = Path(emsdk_root)
        em_dir = emsdk_path / "upstream/emscripten"
        env["EMSDK"] = str(emsdk_path)
        env["PATH"] = f"{emsdk_path}:{em_dir}:{env.get('PATH', '')}"
        node_bins = sorted((emsdk_path / "node").glob("*/bin/node"))
        if node_bins:
            env["EMSDK_NODE"] = str(node_bins[-1])
    if not shutil.which("emcmake", path=env.get("PATH", "")):
        raise RuntimeError("XSYSTEM4_EMSDK_NOT_FOUND")
    return env


def build_input(name: str) -> bool:
    if name.startswith(("platform/retrom/node_modules/", "build/", "dist/", "target/")):
        return False
    if name.lower().endswith((".ttf", ".otf", ".sf2", ".sf3")):
        return False
    return (
        name.startswith((
            "src/",
            "include/",
            "shaders/",
            "cmake/",
            "platform/retrom/",
            "subprojects/libsys4/",
            "tools/",
            ".github/rpg-runtime/",
        ))
        or name in {
            "CMakeLists.txt",
            "COPYING",
            "README.md",
            "RETROM.md",
            "THIRD-PARTY-NOTICES.md",
            "retrom-fork.json",
            "AGENTS.md",
            "meson.build",
            "meson_options.txt",
        }
    )


def write_source_archive(output: Path):
    files = [name for name in sources() if build_input(name) and (ROOT / name).is_file()]
    rows = source_rows()
    identity = {
        "files": files,
        "rows": rows,
        "branch": git("branch", "--show-current"),
        "commit": git("rev-parse", "HEAD"),
        "dirty": bool(git("status", "--porcelain")),
    }
    entries: dict[str, tuple[Path | None, bytes | None]] = {
        name: (ROOT / name, None) for name in files
    }
    entries[".retrom-source.json"] = (
        None,
        (json.dumps(identity, sort_keys=True, indent=2) + "\n").encode(),
    )
    with output.open("wb") as raw_file, gzip.GzipFile(
        filename="", mode="wb", fileobj=raw_file, mtime=0
    ) as gz, tarfile.open(fileobj=gz, mode="w|") as tar:
        for name, (path, content) in sorted(entries.items()):
            payload = content if content is not None else path.read_bytes()
            info = tarfile.TarInfo("xsystem4/" + name)
            info.size = len(payload)
            info.mtime = 0
            info.uid = 0
            info.gid = 0
            info.uname = ""
            info.gname = ""
            info.mode = 0o755 if path and (path.stat().st_mode & 0o111) else 0o644
            tar.addfile(info, io.BytesIO(payload))


def verify_no_native_dialogs(path: Path):
    text = path.read_text(encoding="utf-8")
    match = FORBIDDEN_DIALOG_RE.search(text)
    if match:
        raise RuntimeError(f"XSYSTEM4_FORBIDDEN_NATIVE_DIALOG_IN_{path.name}: {match.group(0)}")


def main():
    output = Path(sys.argv[1])
    if not output.is_absolute() or output.is_symlink() or (output.exists() and any(output.iterdir())):
        raise ValueError("XSYSTEM4_EMPTY_ABSOLUTE_OUTPUT_REQUIRED")
    output.mkdir(parents=True, exist_ok=True)

    run("npm", "ci", "--prefix", "platform/retrom")
    run("npm", "test", "--prefix", "platform/retrom")

    source = tree_digest()
    font_root = ROOT / "dist/retrom-inputs/font"
    font = font_root / "NotoSansSC.ttf"
    font_license = font_root / "OFL.txt"
    fetch_verified(
        f"https://raw.githubusercontent.com/google/fonts/{FONT_COMMIT}/ofl/notosanssc/NotoSansSC%5Bwght%5D.ttf",
        font,
        FONT_SHA,
    )
    fetch_verified(
        f"https://raw.githubusercontent.com/google/fonts/{FONT_COMMIT}/ofl/notosanssc/OFL.txt",
        font_license,
        FONT_LICENSE_SHA,
    )

    env = resolve_emsdk_env()
    build_dir = ROOT / "build/retrom"
    download_dir = ROOT / "dist/retrom-inputs/deps"
    install_dir = build_dir / "install"
    jobs = os.environ.get("XSYSTEM4_BUILD_JOBS", "4")

    run(
        "emcmake",
        "cmake",
        "-G",
        "Ninja",
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DXSYSTEM4_SOURCE_DIR={ROOT}",
        f"-DXSYSTEM4_DOWNLOAD_DIR={download_dir}",
        f"-DXSYSTEM4_INSTALL_DIR={install_dir}",
        "-S",
        str(ROOT / "platform/retrom/deps"),
        "-B",
        str(build_dir),
        env=env,
    )
    run("cmake", "--build", str(build_dir), "--", f"-j{jobs}", env=env)

    esbuild = str(ROOT / "platform/retrom/node_modules/.bin/esbuild")
    banner = "/*! xsystem4: GPL-2.0-or-later; see COPYING, THIRD-PARTY-NOTICES.md and xsystem4-source.tar.gz. */"
    run(
        esbuild,
        "platform/retrom/bridge.mjs",
        "--bundle",
        "--format=esm",
        "--target=es2022",
        "--legal-comments=inline",
        "--minify",
        f"--banner:js={banner}",
        f"--outfile={output / 'xsystem4-bridge.mjs'}",
    )

    shutil.copyfile(install_dir / "xsystem4.js", output / "xsystem4.js")
    shutil.copyfile(install_dir / "xsystem4.wasm", output / "xsystem4.wasm")
    shutil.copyfile(font, output / "font.ttf")
    shutil.copyfile(font_license, output / "FONT-OFL.txt")
    shutil.copyfile(ROOT / "COPYING", output / "COPYING")
    shutil.copyfile(ROOT / "THIRD-PARTY-NOTICES.md", output / "THIRD-PARTY-NOTICES.md")
    write_source_archive(output / "xsystem4-source.tar.gz")

    verify_no_native_dialogs(output / "xsystem4-bridge.mjs")
    verify_no_native_dialogs(output / "xsystem4.js")

    if tree_digest() != source:
        raise ValueError("XSYSTEM4_SOURCE_CHANGED_DURING_BUILD")

    descriptor = {
        "schemaVersion": 1,
        "kind": "RETROM_CORE_CANDIDATE_V1",
        "coreId": "xsystem4",
        "repository": "https://github.com/retrom-project/xsystem4",
        "branch": git("branch", "--show-current"),
        "commit": git("rev-parse", "HEAD"),
        "dirty": bool(git("status", "--porcelain")),
        "sourceTreeSha256": source,
        "adapterAbi": "xsystem4-host-v1",
        "files": [
            {"filename": p.name, "sizeBytes": p.stat().st_size, "sha256": digest(p)}
            for p in sorted(output.iterdir())
        ],
    }
    (output / "retrom-core-candidate.json").write_text(
        json.dumps(descriptor, sort_keys=True, indent=2) + "\n", encoding="utf-8"
    )


if __name__ == "__main__":
    main()
