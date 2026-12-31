# SPDX-FileCopyrightText: 2026 project contributors
# SPDX-License-Identifier: GPL-3.0-only

import base64
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

import client
import merge


def fake_remote(mode):
    hello = json.loads(sys.stdin.buffer.readline())
    if "worker_sha256" not in hello:
        raise ValueError("Missing Chandra worker hash.")
    print(json.dumps({"ok": True, "need_worker": False}), flush=True)
    request = json.loads(sys.stdin.buffer.readline())
    if request["command"] != "lookup" or "image" in request:
        raise ValueError("The initial lookup unexpectedly contains an image.")
    if mode == "fail":
        print(json.dumps({"ok": False, "error": "remote cache unavailable"}), flush=True)
        return
    digest = request["sha256"]
    if mode == "miss":
        print(json.dumps({"ok": True, "hit": False, "bundle": None}), flush=True)
        request = json.loads(sys.stdin.buffer.readline())
        image = base64.b64decode(request["image"])
        if request["command"] != "recognize" or hashlib.sha256(image).hexdigest() != digest:
            raise ValueError("Invalid image upload.")
    bundle = {
        "markdown": "Test ![plot](figure.webp)",
        "html": "<p>Test</p>",
        "chunks": [],
        "images": {"figure.webp": base64.b64encode(b"image").decode("ascii")},
        "metadata": {"image_sha256": digest, "identity": {"revision": "test"}},
    }
    print(json.dumps({"ok": True, "hit": mode == "hit", "bundle": bundle}), flush=True)


class ChandraClientTest(unittest.TestCase):
    def test_cache_hit_never_sends_image(self):
        command = [sys.executable, __file__, "--fake-remote", "hit"]
        with patch.object(client, "ssh_command", return_value=command):
            bundle, hit = client.request_page(b"the input", "host", "/remote")
        self.assertTrue(hit)
        self.assertEqual(bundle["markdown"], "Test ![plot](figure.webp)")

    def test_cache_miss_sends_matching_image(self):
        command = [sys.executable, __file__, "--fake-remote", "miss"]
        with patch.object(client, "ssh_command", return_value=command):
            bundle, hit = client.request_page(b"the input", "host", "/remote")
        self.assertFalse(hit)
        self.assertEqual(bundle["metadata"]["image_sha256"], hashlib.sha256(b"the input").hexdigest())

    def test_remote_errors_are_reported(self):
        command = [sys.executable, __file__, "--fake-remote", "fail"]
        with patch.object(client, "ssh_command", return_value=command):
            with self.assertRaisesRegex(RuntimeError, "remote cache unavailable"):
                client.request_page(b"the input", "host", "/remote")

    def test_worker_is_deployed_and_reused_automatically(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            local = root / "local"
            remote = root / "remote"
            local.mkdir()
            remote.mkdir()
            fake_worker = (
                "import json, sys\n"
                "request = json.loads(sys.stdin.readline())\n"
                "assert request['command'] == 'lookup'\n"
                "bundle = {'markdown':'ok','html':'','chunks':[],'images':{},"
                "'metadata':{'image_sha256':request['sha256'],'identity':{'revision':'test'}}}\n"
                "print(json.dumps({'ok':True,'hit':True,'bundle':bundle}), flush=True)\n"
            )
            (local / "worker.py").write_text(fake_worker, encoding="utf-8")
            command = [sys.executable, "-u", "-c", client.BOOTSTRAP, str(remote)]
            with patch.object(client, "__file__", str(local / "client.py")), patch.object(
                client, "ssh_command", return_value=command
            ):
                self.assertTrue(client.request_page(b"input", "host", "/remote")[1])
                deployed = remote / ".scantailor-chandra" / "worker.py"
                self.assertEqual(deployed.read_text(encoding="utf-8"), fake_worker)
                self.assertTrue(client.request_page(b"input", "host", "/remote")[1])

    def test_output_is_stable_and_preserves_existing_changes(self):
        with tempfile.TemporaryDirectory() as temporary:
            destination = Path(temporary) / "scan_0060"
            bundle = {
                "markdown": "Text ![x](figure.webp)",
                "html": "<p>Text</p>",
                "chunks": [],
                "images": {"figure.webp": base64.b64encode(b"image").decode("ascii")},
                "metadata": {"image_sha256": "a" * 64, "identity": {"revision": "test"}},
            }
            self.assertTrue(client.write_bundle(bundle, destination, "scan_0060"))
            self.assertEqual((destination / "figure.webp").read_bytes(), b"image")
            self.assertFalse(client.write_bundle(bundle, destination, "scan_0060"))
            (destination / "scan_0060.md").write_text("manual edit", encoding="utf-8")
            self.assertTrue(client.write_bundle(bundle, destination, "scan_0060"))
            backups = list((Path(temporary) / ".scantailor-chandra-backups").iterdir())
            self.assertEqual(len(backups), 1)
            self.assertEqual((backups[0] / "scan_0060.md").read_text(encoding="utf-8"), "manual edit")

    def test_interrupted_page_replacement_restores_previous_output(self):
        with tempfile.TemporaryDirectory() as temporary:
            destination = Path(temporary) / "page"
            bundle = {
                "markdown": "original",
                "html": "",
                "chunks": [],
                "images": {},
                "metadata": {"image_sha256": "a" * 64, "identity": {"revision": "test"}},
            }
            client.write_bundle(bundle, destination, "page")
            bundle["markdown"] = "replacement"
            rename = Path.rename

            def interrupted(path, target):
                if path.name == "page" and path.parent.name.startswith(".chandra-stage-"):
                    raise InterruptedError("cancelled")
                return rename(path, target)

            with patch.object(Path, "rename", new=interrupted):
                with self.assertRaises(InterruptedError):
                    client.write_bundle(bundle, destination, "page")
            self.assertEqual((destination / "page.md").read_text(encoding="utf-8"), "original")

    def test_rejects_unsafe_names_and_ssh_arguments(self):
        with self.assertRaises(ValueError):
            client.ssh_command("-oProxyCommand=bad", "/home/user/project")
        with self.assertRaises(ValueError):
            client.ssh_command("host", "relative/path")
        bundle = {"markdown": "", "html": "", "chunks": [], "metadata": {}, "images": {"../x": ""}}
        with self.assertRaises(ValueError):
            client.bundle_files(bundle, "page")

    @unittest.skipUnless(os.name == "posix", "The SSH cancellation fixture needs POSIX signals.")
    def test_cancellation_terminates_the_local_ssh_child(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            ssh = root / "ssh"
            ssh.write_text(
                "#!/usr/bin/env python3\n"
                "import json, os, pathlib, signal, sys, time\n"
                "ready = pathlib.Path(os.environ['CHANDRA_TEST_READY'])\n"
                "stopped = pathlib.Path(os.environ['CHANDRA_TEST_STOPPED'])\n"
                "def stop(*args):\n"
                "    stopped.write_text('stopped')\n"
                "    sys.exit(0)\n"
                "signal.signal(signal.SIGTERM, stop)\n"
                "json.loads(sys.stdin.readline())\n"
                "print(json.dumps({'ok':True,'need_worker':False}), flush=True)\n"
                "json.loads(sys.stdin.readline())\n"
                "print(json.dumps({'ok':True,'hit':False}), flush=True)\n"
                "json.loads(sys.stdin.readline())\n"
                "ready.write_text('ready')\n"
                "while True: time.sleep(1)\n",
                encoding="utf-8",
            )
            ssh.chmod(0o700)
            image = root / "page.png"
            image.write_bytes(b"image")
            ready = root / "ready"
            stopped = root / "stopped"
            environment = os.environ.copy()
            environment["PATH"] = str(root) + os.pathsep + environment.get("PATH", "")
            environment["CHANDRA_TEST_READY"] = str(ready)
            environment["CHANDRA_TEST_STOPPED"] = str(stopped)
            process = subprocess.Popen(
                [
                    sys.executable,
                    client.__file__,
                    str(image),
                    "--host",
                    "host",
                    "--remote-project",
                    "/remote",
                    "--output-dir",
                    str(root / "output"),
                    "--page-name",
                    "page",
                ],
                env=environment,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )
            try:
                deadline = time.monotonic() + 10
                while not ready.exists() and process.poll() is None and time.monotonic() < deadline:
                    time.sleep(0.05)
                self.assertTrue(ready.exists(), "The fake SSH process did not receive the image.")
                process.terminate()
                _, error = process.communicate(timeout=10)
                self.assertNotEqual(process.returncode, 0)
                self.assertIn(b"cancelled", error)
                self.assertTrue(stopped.exists(), "The local SSH process did not receive SIGTERM.")
                self.assertFalse((root / "output").exists())
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()

    def test_merge_preserves_page_order_and_rewrites_image_links(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            bundle = {
                "markdown": "Page ![figure](image.webp)",
                "html": "",
                "chunks": [],
                "images": {"image.webp": base64.b64encode(b"image").decode("ascii")},
                "metadata": {"image_sha256": "a" * 64, "identity": {"revision": "test"}},
            }
            client.write_bundle(bundle, root / "second page", "second page")
            bundle["markdown"] = "    indented code\n\nFirst ![figure](image.webp)"
            client.write_bundle(bundle, root / "first", "first")
            self.assertTrue(merge.merge_pages(root, ["first", "second page"], "document.md"))
            text = (root / "document.md").read_text(encoding="utf-8")
            self.assertIn("![figure](first/image.webp)", text)
            self.assertIn("![figure](second%20page/image.webp)", text)
            self.assertIn("\n\n    indented code\n\nFirst", text)
            self.assertLess(text.index("First"), text.index("Page !"))
            self.assertFalse(merge.merge_pages(root, ["first", "second page"], "document.md"))
            bundle["metadata"]["identity"] = {"revision": "different"}
            client.write_bundle(bundle, root / "second page", "second page")
            with self.assertRaisesRegex(ValueError, "different model versions"):
                merge.merge_pages(root, ["first", "second page"], "document.md")
            bundle["metadata"]["identity"] = {"revision": "test"}
            bundle["markdown"] = "Changed page"
            client.write_bundle(bundle, root / "second page", "second page")
            with patch.object(merge.os, "replace", side_effect=InterruptedError("cancelled")):
                with self.assertRaises(InterruptedError):
                    merge.merge_pages(root, ["first", "second page"], "document.md")
            self.assertEqual((root / "document.md").read_text(encoding="utf-8"), text)
            self.assertEqual(list(root.glob(".chandra-document-*")), [])
            (root / "first" / "first.md").write_text("manual edit", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "modified"):
                merge.merge_pages(root, ["first", "second page"], "document.md")
            self.assertEqual((root / "document.md").read_text(encoding="utf-8"), text)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--fake-remote":
        fake_remote(sys.argv[2])
    else:
        unittest.main()
