#!/usr/bin/env python3
"""Stage the houji GPU firmware into .cache/firmware/houji-gpu and check every pin; nothing enters Git.

Sources, first match wins:
  1. the cache itself, when every required file already matches its pin;
  2. --dir DIR or HOUJI_GPU_FIRMWARE_DIR: a directory holding the original file names (searched recursively);
  3. --url URL or HOUJI_GPU_FIRMWARE_URL: a .tar, .tar.gz or .zip of those files. HOUJI_GPU_FIRMWARE_TOKEN (or GITHUB_TOKEN for
     GitHub hosts) is sent as a bearer token; GitHub release-asset API URLs get Accept: application/octet-stream. With
     HOUJI_GPU_FIRMWARE_KEY the download is first decrypted with `openssl enc -d -aes-256-cbc -pbkdf2 -pass env:HOUJI_GPU_FIRMWARE_KEY`;
  4. the local extraction <workspace>/build/gpu-private/rom-fw (two levels above the device repository).
The script never prints firmware bytes, URLs or tokens. --check only verifies the cache.
"""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import urllib.parse
import urllib.request
import zipfile

ROOT = Path(__file__).resolve().parents[1]
PINS = ROOT / 'scripts/data/adreno-inputs-houji.json'
GMU_KEY = 'qcom/gmu_gen70900.bin'
GMU_BLOCKS = 15   # Sm8550Platform ShengGmu.c: AdrenoFirmwarePlanGmu must report exactly 15 blocks


def sha(data):
    return hashlib.sha256(data).hexdigest()


def matches(data, pin):
    return data is not None and len(data) == pin['bytes'] and sha(data) == pin['sha256']


def gmu_blocks(data):
    """a6xx_gmu_fw_load's walk: {addr, size, type, value} headers, each followed by size bytes."""
    at, count = 0, 0
    while at < len(data):
        if at + 16 > len(data):
            raise SystemExit('GMU firmware ends inside a block header')
        _, size, _, _ = struct.unpack_from('<IIII', data, at)
        if size & 3 or at + 16 + size > len(data):
            raise SystemExit('GMU firmware block %d is malformed' % count)
        at += 16 + size
        count += 1
    return count


def device_dir():
    value = os.environ.get('UNIXNU_DEVICE')
    return Path(value).resolve() if value else ROOT


def find(directory, name):
    hits = sorted(p for p in Path(directory).rglob(name) if p.is_file())
    return hits


def from_dir(directory, pins):
    found = {}
    for key, pin in pins.items():
        for path in find(directory, pin['source_name']):
            data = path.read_bytes()
            if matches(data, pin):
                found[key] = data
                break
    return found


def download(url):
    token = os.environ.get('HOUJI_GPU_FIRMWARE_TOKEN')
    host = urllib.parse.urlsplit(url).hostname or ''
    if not token and (host.endswith('github.com') or host.endswith('githubusercontent.com')):
        token = os.environ.get('GITHUB_TOKEN') or os.environ.get('GH_TOKEN')
    headers = {'User-Agent': 'houji-gpu-firmware-stage'}
    if token:
        headers['Authorization'] = 'Bearer ' + token
    if host == 'api.github.com' and '/releases/assets/' in url:
        headers['Accept'] = 'application/octet-stream'
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=120) as response:
        data = response.read()
    if os.environ.get('HOUJI_GPU_FIRMWARE_KEY'):
        result = subprocess.run(['openssl', 'enc', '-d', '-aes-256-cbc', '-pbkdf2', '-pass', 'env:HOUJI_GPU_FIRMWARE_KEY'],
                                input=data, capture_output=True)
        if result.returncode:
            raise SystemExit('Firmware archive decryption failed')
        data = result.stdout
    return data


def from_archive(data, pins):
    with tempfile.TemporaryDirectory() as temporary:
        target = Path(temporary)
        if data[:4] == b'PK\x03\x04':
            with zipfile.ZipFile(io.BytesIO(data)) as archive:
                for member in archive.infolist():
                    name = Path(member.filename).name
                    if not member.is_dir() and any(name == p['source_name'] for p in pins.values()):
                        (target / name).write_bytes(archive.read(member))
        else:
            with tarfile.open(fileobj=io.BytesIO(data), mode='r:*') as archive:
                for member in archive.getmembers():
                    name = Path(member.name).name
                    if member.isfile() and any(name == p['source_name'] for p in pins.values()):
                        (target / name).write_bytes(archive.extractfile(member).read())
        return from_dir(target, pins)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--dir', default=os.environ.get('HOUJI_GPU_FIRMWARE_DIR'))
    parser.add_argument('--url', default=os.environ.get('HOUJI_GPU_FIRMWARE_URL'))
    parser.add_argument('--check', action='store_true', help='only verify the cache')
    args = parser.parse_args()
    spec = json.loads(PINS.read_text())['firmware']
    pins = spec['files']
    cache = ROOT / spec['cache']
    required = [key for key, pin in pins.items() if pin.get('required')]
    current = {key: (cache / key).read_bytes() if (cache / key).is_file() else None for key in pins}
    good = {key for key, data in current.items() if matches(data, pins[key])}
    source = 'cache'
    if not set(required) <= good and not args.check:
        candidates = []
        if args.dir:
            candidates.append(('HOUJI_GPU_FIRMWARE_DIR', lambda: from_dir(args.dir, pins)))
        if args.url:
            candidates.append(('HOUJI_GPU_FIRMWARE_URL', lambda: from_archive(download(args.url), pins)))
        local = device_dir().parents[1] / 'build/gpu-private/rom-fw'
        candidates.append(('workspace build/gpu-private/rom-fw', lambda: from_dir(local, pins) if local.is_dir() else {}))
        for label, load in candidates:
            found = load()
            if set(required) - good <= set(found):
                cache.mkdir(parents=True, exist_ok=True)
                # The device repository does not ignore .cache/: keep the copies out of `git status` and any `git add -A`.
                (cache / '.gitignore').write_text('*\n')
                for key, data in found.items():
                    path = cache / key
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(data)
                    path.chmod(0o644)
                    good.add(key)
                source = label
                break
    missing = [key for key in required if key not in good]
    if missing:
        raise SystemExit('FAIL: GPU firmware missing or not matching its pin: ' + ', '.join(missing) +
                         ' (set HOUJI_GPU_FIRMWARE_DIR or HOUJI_GPU_FIRMWARE_URL)')
    (cache / '.gitignore').write_text('*\n')
    blocks = gmu_blocks((cache / GMU_KEY).read_bytes())
    if blocks != GMU_BLOCKS:
        raise SystemExit('FAIL: %s has %d blocks; ShengGmu.c requires %d' % (GMU_KEY, blocks, GMU_BLOCKS))
    for key in sorted(pins):
        state = 'ok' if key in good else 'absent (optional)'
        print('%-36s %6d B %s  %s' % (key, pins[key]['bytes'], pins[key]['sha256'][:16], state))
    print('PASS: %d required houji GPU firmware files match their pins (source: %s); GMU image has %d blocks'
          % (len(required), source, blocks))


if __name__ == '__main__':
    main()
