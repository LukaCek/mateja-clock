#!/usr/bin/env python3
"""Regenerate the deterministic, pinned browser asset from the npm package.
Run with: python tools/build_amr_codec.py /path/to/audio-decode-amr-1.3.1.tgz
No install or package build scripts are executed. Firmware never downloads it.
"""
import base64, gzip, hashlib, pathlib, sys, tarfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
PACKAGE_SHA512='rYwY8HpmAwptaQDeNAoccbzbcYteHmL4s+KWVW8Y+NgJugQFhApsFeqs0ljVmuI2TvOmZRivMJwvg6++MdsUaA=='
p=pathlib.Path(sys.argv[1])
assert base64.b64encode(hashlib.sha512(p.read_bytes()).digest()).decode()==PACKAGE_SHA512, 'Unexpected package bytes'
with tarfile.open(p,'r:gz') as t:
    wasm=t.extractfile('package/src/amr.wasm.js').read().decode()
    glue=t.extractfile('package/decode-amr.js').read().decode()
    license=t.extractfile('package/LICENSE').read()
assert wasm.endswith('export default createAMR;\n')
assert glue.count("import createAMR from './src/amr.wasm.js'")==1
wasm=wasm.removesuffix('export default createAMR;\n')
glue=glue.replace("import createAMR from './src/amr.wasm.js'","").replace('export default async function decode','async function decode').replace('export async function decoder','async function decoder')
out=(wasm+'\n'+glue+'\n'+(ROOT/'assets/amr_codec/container.js').read_text()).encode()
(ROOT/'assets/amr_codec.js.gz').write_bytes(gzip.compress(out,compresslevel=9,mtime=0))
(ROOT/'assets/amr_codec/LICENSE').write_bytes(license)
print('JS bytes',len(out),'gzip bytes',(ROOT/'assets/amr_codec.js.gz').stat().st_size)
print('gzip sha256',hashlib.sha256((ROOT/'assets/amr_codec.js.gz').read_bytes()).hexdigest())
