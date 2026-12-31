# SPDX-FileCopyrightText: 2026 project contributors
# SPDX-License-Identifier: GPL-3.0-only

import base64
import hashlib
import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import worker


class ChandraWorkerTest(unittest.TestCase):
    def test_cache_survives_worker_restart_and_tracks_model_identity(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            calls = []

            class FakeManager:
                def __init__(self, method):
                    self.method = method

                def generate(self, items, **kwargs):
                    calls.append(items)
                    return [
                        SimpleNamespace(
                            error=False,
                            markdown="result",
                            html="<p>result</p>",
                            chunks=[],
                            images={},
                            page_box=[0, 0, 10, 10],
                            token_count=4,
                        )
                    ]

            fake = SimpleNamespace(
                BatchInputItem=lambda image, prompt_type: image,
                InferenceManager=FakeManager,
                load_file=lambda name: [Path(name).read_bytes()],
            )
            fake_torch = SimpleNamespace(cuda=SimpleNamespace(is_available=lambda: True))
            data = b"example image"
            digest = hashlib.sha256(data).hexdigest()
            encoded = base64.b64encode(data).decode("ascii")
            with patch.dict(sys.modules, {"chandra": fake, "torch": fake_torch}), patch.dict(os.environ), patch.object(
                worker, "model_identity", return_value=({"revision": "one"}, root)
            ):
                first = worker.ChandraWorker(root, root)
                self.assertIsNone(first.lookup(digest))
                result, hit = first.recognize(digest, encoded)
                self.assertFalse(hit)
                self.assertEqual(result["markdown"], "result")
                second = worker.ChandraWorker(root, root)
                self.assertEqual(second.lookup(digest), result)
                self.assertTrue(second.recognize(digest, encoded)[1])
                self.assertEqual(len(calls), 1)
                with self.assertRaises(ValueError):
                    second.recognize(digest, base64.b64encode(b"different").decode("ascii"))
            with patch.object(worker, "model_identity", return_value=({"revision": "two"}, root)):
                self.assertIsNone(worker.ChandraWorker(root, root).lookup(digest))

    def test_missing_cuda_is_reported_without_caching(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            data = b"example image"
            digest = hashlib.sha256(data).hexdigest()
            fake_torch = SimpleNamespace(cuda=SimpleNamespace(is_available=lambda: False))
            with patch.dict(sys.modules, {"torch": fake_torch}), patch.dict(os.environ), patch.object(
                worker, "model_identity", return_value=({"revision": "one"}, root)
            ):
                instance = worker.ChandraWorker(root, root)
                with self.assertRaisesRegex(RuntimeError, "CUDA is unavailable"):
                    instance.recognize(digest, base64.b64encode(data).decode("ascii"))
                self.assertIsNone(instance.lookup(digest))


if __name__ == "__main__":
    unittest.main()
