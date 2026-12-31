#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 project contributors
# SPDX-License-Identifier: GPL-3.0-only

"""Private SSH bridge and idle-expiring Chandra worker."""

import argparse
import base64
import fcntl
import hashlib
import importlib.metadata
import io
import json
import os
from pathlib import Path
import socket
import sqlite3
import stat
import subprocess
import sys
import tempfile
import threading
import time
import traceback

MAX_MESSAGE = 128 * 1024 * 1024
MAX_IMAGE = 64 * 1024 * 1024
IDLE_SECONDS = 300


def read_message(stream):
    line = stream.readline(MAX_MESSAGE + 1)
    if not line:
        return None
    if len(line) > MAX_MESSAGE or not line.endswith(b"\n"):
        raise ValueError("Incomplete or oversized Chandra request.")
    value = json.loads(line)
    if not isinstance(value, dict):
        raise ValueError("Chandra request must be a JSON object.")
    return value


def write_message(stream, value):
    encoded = json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8") + b"\n"
    if len(encoded) > MAX_MESSAGE:
        raise ValueError("Chandra response is too large.")
    stream.write(encoded)
    stream.flush()


def private_directory(path):
    path.mkdir(mode=0o700, parents=True, exist_ok=True)
    info = path.lstat()
    if not stat.S_ISDIR(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise RuntimeError(f"Unsafe Chandra cache directory: {path}")


def model_identity(project):
    model_root = project / "cache/huggingface/hub/models--datalab-to--chandra-ocr-2"
    revision = (model_root / "refs/main").read_text(encoding="utf-8").strip()
    if len(revision) != 40 or any(c not in "0123456789abcdef" for c in revision):
        raise ValueError("Invalid cached Chandra model revision.")
    snapshot = model_root / "snapshots" / revision
    if not snapshot.is_dir():
        raise FileNotFoundError(f"Cached Chandra model snapshot not found: {snapshot}")
    identity = {
        "revision": revision,
        "chandra": importlib.metadata.version("chandra-ocr"),
        "transformers": importlib.metadata.version("transformers"),
        "torch": importlib.metadata.version("torch"),
        "pillow": importlib.metadata.version("pillow"),
        "worker": hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        "options": {
            "method": "hf",
            "prompt": "ocr_layout",
            "images": True,
            "headers_footers": False,
            "max_output_tokens": 12384,
            "min_image_dim": 1536,
            "bbox_scale": 1000,
            "device": "cuda",
            "attention": "default",
        },
    }
    return identity, snapshot


def image_hash(value):
    if not isinstance(value, str) or len(value) != 64 or any(c not in "0123456789abcdef" for c in value):
        raise ValueError("Invalid image SHA-256.")
    return value


class ChandraWorker:
    def __init__(self, project, runtime):
        self.project = project
        self.runtime = runtime
        self.identity, self.snapshot = model_identity(project)
        self.identity_json = json.dumps(self.identity, sort_keys=True, separators=(",", ":"))
        self.inference_lock = threading.Lock()
        self.manager = None
        self._initialize_database()

    def _initialize_database(self):
        with sqlite3.connect(self.runtime / "results.sqlite3") as db:
            db.execute(
                "CREATE TABLE IF NOT EXISTS results ("
                "identity TEXT NOT NULL, image_hash TEXT NOT NULL, result TEXT NOT NULL, "
                "PRIMARY KEY (identity, image_hash))"
            )

    def lookup(self, digest):
        digest = image_hash(digest)
        with sqlite3.connect(self.runtime / "results.sqlite3") as db:
            row = db.execute(
                "SELECT result FROM results WHERE identity = ? AND image_hash = ?",
                (self.identity_json, digest),
            ).fetchone()
        return None if row is None else json.loads(row[0])

    def recognize(self, digest, encoded):
        digest = image_hash(digest)
        if not isinstance(encoded, str) or len(encoded) > ((MAX_IMAGE + 2) // 3) * 4:
            raise ValueError("Invalid or oversized Chandra image.")
        data = base64.b64decode(encoded, validate=True)
        if not data or len(data) > MAX_IMAGE or hashlib.sha256(data).hexdigest() != digest:
            raise ValueError("Chandra image does not match the requested SHA-256.")
        with self.inference_lock:
            cached = self.lookup(digest)
            if cached is not None:
                return cached, True
            os.environ["HF_HOME"] = str(self.project / "cache/huggingface")
            os.environ["MODEL_CHECKPOINT"] = str(self.snapshot)
            os.environ["HF_HUB_OFFLINE"] = "1"
            os.environ["MIN_IMAGE_DIM"] = "1536"
            os.environ["BBOX_SCALE"] = "1000"
            os.environ["TORCH_DEVICE"] = "cuda"
            os.environ["TORCH_ATTN"] = ""
            import torch

            if not torch.cuda.is_available():
                raise RuntimeError("CUDA is unavailable on the Chandra host.")
            from chandra import BatchInputItem, InferenceManager, load_file

            if self.manager is None:
                self.manager = InferenceManager(method="hf")
            with tempfile.NamedTemporaryFile(suffix=".png", dir=self.runtime) as image:
                image.write(data)
                image.flush()
                pages = load_file(image.name)
            if len(pages) != 1:
                raise ValueError("Chandra input must contain exactly one page.")
            results = self.manager.generate(
                [BatchInputItem(image=pages[0], prompt_type="ocr_layout")],
                max_output_tokens=12384,
                include_images=True,
                include_headers_footers=False,
            )
            if len(results) != 1 or results[0].error:
                raise RuntimeError("Chandra did not successfully recognize the page.")
            result = results[0]
            images = {}
            for name, image in result.images.items():
                if (
                    not isinstance(name, str)
                    or Path(name).name != name
                    or name in (".", "..")
                    or "\\" in name
                    or any(ord(char) < 32 for char in name)
                ):
                    raise ValueError("Chandra returned an unsafe image name.")
                image_format = {".webp": "WEBP", ".png": "PNG", ".jpg": "JPEG", ".jpeg": "JPEG"}.get(
                    Path(name).suffix.lower()
                )
                if image_format is None:
                    raise ValueError(f"Chandra returned an unsupported image type: {name}")
                output = io.BytesIO()
                image.save(output, format=image_format)
                images[name] = base64.b64encode(output.getvalue()).decode("ascii")
            bundle = {
                "markdown": result.markdown,
                "html": result.html,
                "chunks": result.chunks,
                "images": images,
                "metadata": {
                    "image_sha256": digest,
                    "identity": self.identity,
                    "page_box": result.page_box,
                    "token_count": result.token_count,
                },
            }
            serialized = json.dumps(bundle, ensure_ascii=False, separators=(",", ":"))
            if len(serialized.encode("utf-8")) > MAX_MESSAGE - 1024:
                raise ValueError("Chandra output is too large to transfer.")
            with sqlite3.connect(self.runtime / "results.sqlite3") as db:
                db.execute(
                    "INSERT INTO results(identity, image_hash, result) VALUES (?, ?, ?)",
                    (self.identity_json, digest, serialized),
                )
            return bundle, False


def send_request(path, request):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
        connection.connect(str(path))
        with connection.makefile("rwb") as stream:
            write_message(stream, request)
            response = read_message(stream)
    if response is None:
        raise RuntimeError("Chandra worker disconnected.")
    return response


class Server:
    def __init__(self, project, runtime):
        self.worker = ChandraWorker(project, runtime)
        self.socket_path = runtime / "worker.sock"
        self.state = threading.Lock()
        self.active = 0
        self.last_activity = time.monotonic()
        self.stopping = False

    def handle(self, request):
        command = request.get("command")
        if command == "ping":
            return {"ok": True, "identity": self.worker.identity}
        if command == "lookup":
            bundle = self.worker.lookup(request.get("sha256"))
            return {"ok": True, "hit": bundle is not None, "bundle": bundle}
        if command == "recognize":
            bundle, hit = self.worker.recognize(request.get("sha256"), request.get("image"))
            return {"ok": True, "hit": hit, "bundle": bundle}
        if command == "stop":
            with self.state:
                if self.active > 1:
                    raise RuntimeError("The Chandra worker is busy.")
                self.stopping = True
            return {"ok": True}
        raise ValueError("Unknown Chandra worker command.")

    def handle_connection(self, connection):
        try:
            with connection:
                try:
                    with connection.makefile("rwb") as stream:
                        request = read_message(stream)
                        if request is None:
                            return
                        try:
                            response = self.handle(request)
                        except Exception as error:
                            traceback.print_exc()
                            response = {"ok": False, "error": str(error)}
                        write_message(stream, response)
                except (BrokenPipeError, ConnectionResetError):
                    pass
        finally:
            with self.state:
                self.active -= 1
                self.last_activity = time.monotonic()

    def serve(self):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
            listener.bind(str(self.socket_path))
            os.chmod(self.socket_path, 0o600)
            inode = self.socket_path.lstat().st_ino
            listener.listen()
            listener.settimeout(1)
            try:
                while True:
                    with self.state:
                        if self.stopping or (not self.active and time.monotonic() - self.last_activity >= IDLE_SECONDS):
                            break
                    try:
                        connection, _ = listener.accept()
                    except socket.timeout:
                        continue
                    with self.state:
                        self.active += 1
                    threading.Thread(target=self.handle_connection, args=(connection,), daemon=True).start()
            finally:
                if self.socket_path.exists() and self.socket_path.lstat().st_ino == inode:
                    self.socket_path.unlink()


def ensure_server(project, runtime):
    path = runtime / "worker.sock"
    lock_path = runtime / "worker.lock"
    descriptor = os.open(lock_path, os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW, 0o600)
    with os.fdopen(descriptor, "r+b") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        expected_identity, _ = model_identity(project)
        try:
            response = send_request(path, {"command": "ping"})
            if response.get("ok"):
                if response.get("identity") == expected_identity:
                    return path
                stopped = send_request(path, {"command": "stop"})
                if not stopped.get("ok"):
                    raise RuntimeError(stopped.get("error", "Could not restart the changed Chandra worker."))
                deadline = time.monotonic() + 10
                while path.exists() and time.monotonic() < deadline:
                    time.sleep(0.1)
                if path.exists():
                    raise RuntimeError("The outdated Chandra worker did not stop.")
        except (FileNotFoundError, ConnectionRefusedError, ConnectionResetError, BrokenPipeError):
            pass
        if path.exists():
            info = path.lstat()
            if not stat.S_ISSOCK(info.st_mode) or info.st_uid != os.getuid():
                raise RuntimeError(f"Refusing to remove an unsafe Chandra socket: {path}")
            path.unlink()
        log_descriptor = os.open(runtime / "worker.log", os.O_CREAT | os.O_WRONLY | os.O_APPEND | os.O_NOFOLLOW, 0o600)
        with os.fdopen(log_descriptor, "ab") as log:
            process = subprocess.Popen(
                [sys.executable, str(Path(__file__).resolve()), "--project", str(project), "serve"],
                stdin=subprocess.DEVNULL,
                stdout=log,
                stderr=log,
                start_new_session=True,
                close_fds=True,
            )
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            if process.poll() is not None:
                raise RuntimeError(f"Chandra worker failed to start; see {runtime / 'worker.log'}.")
            try:
                if send_request(path, {"command": "ping"}).get("ok"):
                    return path
            except (FileNotFoundError, ConnectionRefusedError, ConnectionResetError, BrokenPipeError):
                time.sleep(0.1)
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        raise RuntimeError(f"Chandra worker did not start; see {runtime / 'worker.log'}.")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("command", choices=("bridge", "serve", "stop"))
    args = parser.parse_args()
    project = args.project.resolve(strict=True)
    runtime = project / "cache" / "scantailor-chandra"
    private_directory(runtime)
    if args.command == "serve":
        Server(project, runtime).serve()
    elif args.command == "stop":
        response = send_request(runtime / "worker.sock", {"command": "stop"})
        if not response.get("ok"):
            raise RuntimeError(response.get("error", "Could not stop Chandra worker."))
    else:
        path = ensure_server(project, runtime)
        while True:
            request = read_message(sys.stdin.buffer)
            if request is None:
                break
            write_message(sys.stdout.buffer, send_request(path, request))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, sqlite3.Error) as error:
        print(f"Chandra worker: {error}", file=sys.stderr)
        sys.exit(1)
