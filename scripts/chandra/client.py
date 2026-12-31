#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 project contributors
# SPDX-License-Identifier: GPL-3.0-only

"""Run page-level Chandra OCR over SSH without uploading cached pages."""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shlex
import signal
import subprocess
import sys
import tempfile
import uuid

MAX_MESSAGE = 128 * 1024 * 1024
MAX_IMAGE = 64 * 1024 * 1024
MAX_WORKER = 1024 * 1024

BOOTSTRAP = r"""
import base64, hashlib, json, os, pathlib, stat, sys, tempfile
project = pathlib.Path(sys.argv[1]).resolve(strict=True)
root = project / ".scantailor-chandra"
root.mkdir(mode=0o700, exist_ok=True)
info = root.lstat()
if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
    raise RuntimeError(f"Unsafe Chandra deployment directory: {root}")
def read():
    line = sys.stdin.buffer.readline(2 * 1024 * 1024)
    if not line.endswith(b"\n"):
        raise ValueError("Invalid Chandra deployment request.")
    return json.loads(line)
def send(obj):
    sys.stdout.write(json.dumps(obj, separators=(",", ":")) + "\n")
    sys.stdout.flush()
hello = read()
digest = hello.get("worker_sha256")
if not isinstance(digest, str) or len(digest) != 64 or any(c not in "0123456789abcdef" for c in digest):
    raise ValueError("Invalid Chandra worker hash.")
worker = root / "worker.py"
if worker.is_symlink() or (worker.exists() and not worker.is_file()):
    raise ValueError("Unsafe Chandra worker path.")
needs_worker = not worker.is_file() or hashlib.sha256(worker.read_bytes()).hexdigest() != digest
send({"ok": True, "need_worker": needs_worker})
if needs_worker:
    payload = read().get("worker")
    if not isinstance(payload, str) or len(payload) > 1400000:
        raise ValueError("Invalid Chandra worker payload.")
    data = base64.b64decode(payload, validate=True)
    if len(data) > 1048576 or hashlib.sha256(data).hexdigest() != digest:
        raise ValueError("Chandra worker hash mismatch.")
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=root, prefix=".worker-", delete=False) as file:
            temporary = pathlib.Path(file.name)
            file.write(data)
        os.replace(temporary, worker)
    finally:
        if temporary is not None and temporary.exists():
            temporary.unlink()
    send({"ok": True})
os.execv(sys.executable, [sys.executable, str(worker), "--project", str(project), "bridge"])
"""


def read_message(stream):
    line = stream.readline(MAX_MESSAGE + 1)
    if not line or len(line) > MAX_MESSAGE or not line.endswith(b"\n"):
        raise RuntimeError("The remote Chandra worker returned an incomplete or oversized response.")
    value = json.loads(line)
    if not isinstance(value, dict):
        raise ValueError("The remote Chandra response is not a JSON object.")
    if not value.get("ok"):
        raise RuntimeError(value.get("error", "The remote Chandra worker failed."))
    return value


def write_message(stream, value):
    data = json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
    if len(data) > MAX_MESSAGE:
        raise ValueError("The Chandra request is too large.")
    stream.write(data)
    stream.flush()


def ssh_command(host, project):
    if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.@:-]*", host):
        raise ValueError("Invalid SSH host; use a host name from your SSH configuration.")
    if not PurePosixPath(project).is_absolute() or any(ord(char) < 32 for char in project):
        raise ValueError("The remote Chandra project must be an absolute path.")
    remote = PurePosixPath(project)
    command = shlex.join([str(remote / ".venv/bin/python"), "-u", "-c", BOOTSTRAP, project])
    return ["ssh", "-T", "-o", "BatchMode=yes", "-o", "ConnectTimeout=15", "--", host, command]


def request_page(image, host, project):
    if not image or len(image) > MAX_IMAGE:
        raise ValueError("The input image is empty or exceeds 64 MiB.")
    digest = hashlib.sha256(image).hexdigest()
    worker = Path(__file__).with_name("worker.py").read_bytes()
    if not worker or len(worker) > MAX_WORKER:
        raise ValueError("The bundled Chandra worker is empty or too large.")
    with tempfile.TemporaryFile() as errors:
        process = subprocess.Popen(ssh_command(host, project), stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors)
        try:
            write_message(process.stdin, {"worker_sha256": hashlib.sha256(worker).hexdigest()})
            hello = read_message(process.stdout)
            needs_worker = hello.get("need_worker")
            if not isinstance(needs_worker, bool):
                raise ValueError("The remote Chandra deployment status is invalid.")
            if needs_worker:
                write_message(process.stdin, {"worker": base64.b64encode(worker).decode("ascii")})
                read_message(process.stdout)
            write_message(process.stdin, {"command": "lookup", "sha256": digest})
            response = read_message(process.stdout)
            hit = response.get("hit")
            if not isinstance(hit, bool):
                raise ValueError("The remote cache status is invalid.")
            if not hit:
                write_message(
                    process.stdin,
                    {"command": "recognize", "sha256": digest, "image": base64.b64encode(image).decode("ascii")},
                )
                response = read_message(process.stdout)
            process.stdin.close()
            exit_code = process.wait(timeout=30)
            if exit_code:
                errors.seek(0)
                detail = errors.read(16384).decode("utf-8", errors="replace").strip()
                raise RuntimeError(f"SSH Chandra request failed ({exit_code}): {detail}")
            bundle = response.get("bundle")
            metadata = bundle.get("metadata") if isinstance(bundle, dict) else None
            if not isinstance(metadata, dict) or metadata.get("image_sha256") != digest:
                raise ValueError("The Chandra result does not match the input image.")
            return bundle, hit
        except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
            errors.seek(0)
            detail = errors.read(16384).decode("utf-8", errors="replace").strip()
            if detail:
                raise RuntimeError(f"{error}\n{detail}") from error
            raise
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
            if process.stdin and not process.stdin.closed:
                process.stdin.close()
            if process.stdout:
                process.stdout.close()


def safe_name(name):
    return (
        isinstance(name, str)
        and name not in ("", ".", "..")
        and "/" not in name
        and "\\" not in name
        and not any(ord(char) < 32 for char in name)
    )


def bundle_files(bundle, page_name):
    if not safe_name(page_name):
        raise ValueError("The output page name is invalid.")
    if not isinstance(bundle.get("markdown"), str) or not isinstance(bundle.get("html"), str):
        raise ValueError("The Chandra result is missing Markdown or HTML.")
    if not isinstance(bundle.get("chunks"), list) or not isinstance(bundle.get("metadata"), dict):
        raise ValueError("The Chandra result is missing chunks or metadata.")
    if not isinstance(bundle.get("images"), dict):
        raise ValueError("The Chandra result has invalid images.")
    files = {
        f"{page_name}.md": bundle["markdown"].encode("utf-8"),
        f"{page_name}.html": bundle["html"].encode("utf-8"),
        f"{page_name}_chunks.json": json.dumps(bundle["chunks"], ensure_ascii=False, indent=2).encode("utf-8"),
        f"{page_name}_metadata.json": json.dumps(bundle["metadata"], ensure_ascii=False, indent=2).encode("utf-8"),
    }
    for name, encoded in bundle["images"].items():
        if not safe_name(name) or name in files or name == ".scantailor-chandra.json" or not isinstance(encoded, str):
            raise ValueError("The Chandra result contains an unsafe or duplicate image name.")
        files[name] = base64.b64decode(encoded, validate=True)
    return files


def write_bundle(bundle, destination, page_name):
    files = bundle_files(bundle, page_name)
    manifest = {
        "files": {name: hashlib.sha256(data).hexdigest() for name, data in files.items()},
        "image_sha256": bundle["metadata"].get("image_sha256"),
    }
    files[".scantailor-chandra.json"] = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
    destination = destination.absolute()
    parent = destination.parent
    parent.mkdir(parents=True, exist_ok=True)
    if destination.is_symlink() or (destination.exists() and not destination.is_dir()):
        raise ValueError(f"Unsafe Chandra output directory: {destination}")
    if destination.is_dir() and all(
        (destination / name).is_file()
        and not (destination / name).is_symlink()
        and (destination / name).read_bytes() == data
        for name, data in files.items()
    ):
        return False
    with tempfile.TemporaryDirectory(prefix=".chandra-stage-", dir=parent) as temporary:
        stage = Path(temporary) / "page"
        stage.mkdir()
        for name, data in files.items():
            (stage / name).write_bytes(data)
        backup = None
        if destination.exists():
            backup_root = parent / ".scantailor-chandra-backups"
            if backup_root.is_symlink():
                raise ValueError(f"Unsafe Chandra backup directory: {backup_root}")
            backup_root.mkdir(mode=0o700, exist_ok=True)
            backup = backup_root / f"{destination.name}-{uuid.uuid4().hex}"
            destination.rename(backup)
        try:
            stage.rename(destination)
        except OSError:
            if backup is not None:
                backup.rename(destination)
            raise
    return True


def main():
    if sys.version_info < (3, 10):
        raise RuntimeError("The Chandra client requires Python 3.10 or newer.")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--host", required=True)
    parser.add_argument("--remote-project", required=True)
    parser.add_argument("--output-dir", required=True, type=Path)
    parser.add_argument("--page-name", required=True)
    args = parser.parse_args()
    with args.image.open("rb") as source:
        image = source.read(MAX_IMAGE + 1)
    bundle, hit = request_page(image, args.host, args.remote_project)
    written = write_bundle(bundle, args.output_dir, args.page_name)
    print(json.dumps({"cache": "hit" if hit else "miss", "written": written}, ensure_ascii=False))


def cancelled(_signum, _frame):
    raise InterruptedError("Chandra request cancelled.")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, cancelled)
    try:
        main()
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"Chandra client: {error}", file=sys.stderr)
        sys.exit(1)
