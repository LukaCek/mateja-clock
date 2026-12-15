import hashlib
import importlib.util
import io
import json
import math
import struct
from pathlib import Path
import tempfile
import unittest
import wave
import zipfile

spec = importlib.util.spec_from_file_location("pack", Path(__file__).with_name("package_alarm_melodies.py"))
pack = importlib.util.module_from_spec(spec)
spec.loader.exec_module(pack)

def wav(channels=1, amplitude=1000):
    f = io.BytesIO()
    with wave.open(f, "wb") as w:
        w.setparams((channels, 2, 22050, 0, "NONE", "not compressed"))
        w.writeframes(b"".join(struct.pack("<h", round(amplitude*math.sin(2*math.pi*440*i/22050)))*channels for i in range(44100)))
    return f.getvalue()

class MelodyPackageTest(unittest.TestCase):
    def test_asset_pack(self):
        with tempfile.TemporaryDirectory() as d:
            output = Path(d)
            m = pack.build(output, "1.0.0")
            self.assertEqual(len(m["melodies"]), 5)
            with zipfile.ZipFile(output / "mateja-clock-melodies.zip") as z:
                self.assertEqual(json.loads(z.read("manifest.json")), m)
                for item in m["melodies"]:
                    data = z.read(item["filename"])
                    self.assertEqual(hashlib.sha256(data).hexdigest(), item["sha256"])
                    self.assertEqual(len(data), item["size"])
    def test_partial_sample(self):
        data = bytearray(wav()) + b'\0'
        struct.pack_into('<I', data, 4, len(data)-8)
        struct.pack_into('<I', data, 40, len(data)-44)
        with self.assertRaises(ValueError):
            pack.inspect(data)

    def test_bad_wav(self):
        for data in (wav(2), wav()[:-1], b"bad", wav(amplitude=0), wav(amplitude=10000)):
            with self.assertRaises((ValueError, wave.Error)):
                pack.inspect(data)
    def test_duplicate_or_traversal(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for items in ([{"id":"../alarm"}], [{"id":"test","name":"Test"},{"id":"test","name":"Test"}]):
                (root/"manifest.json").write_text(json.dumps({"melodies":items}))
                (root/"test.wav").write_bytes(wav())
                with self.assertRaises(ValueError):
                    pack.build(root/"out", "1.0.0", root)

if __name__ == "__main__":
    unittest.main()
