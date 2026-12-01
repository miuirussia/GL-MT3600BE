#!/usr/bin/env python3
"""Package an exported build for GitHub Releases; does not publish anything."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

from builder import ARTIFACTS, DEFAULT_DEVICE, INPUT, export_directory, load_lock


def package(destination):
    lock = load_lock()
    version = lock['release']
    source = export_directory(lock)
    # Do not publish a stale export after changing the lock.
    if json.loads((source / 'openwrt.lock.json').read_text()) != lock:
        raise RuntimeError('Exported build does not match the current lock.')
    target = source / 'bin/targets' / lock['target']
    images = sorted(target.glob(f'*{lock["device"]}*.bin'))
    if not any(p.name.endswith('-sysupgrade.bin') for p in images):
        raise RuntimeError(lock['device'] + ' sysupgrade image is missing.')
    destination.mkdir(parents=True, exist_ok=True)
    if any(destination.iterdir()):
        raise RuntimeError('Release directory must be empty: ' + str(destination))
    for image in images:
        shutil.copy2(image, destination)
    suffix = '' if lock['device'] == DEFAULT_DEVICE else '-' + lock['device']
    shutil.copy2(source / 'build-manifest.json', destination / f'build-manifest{suffix}.json')
    archive = destination / f'openwrt-{version}-{lock["device"]}-build.tar.zst'
    excluded = {*images, target / 'sha256sums', source / 'build-manifest.json', source / 'SHA256SUMS'}
    paths = [source, *(p for p in sorted(source.rglob('*')) if p not in excluded)]
    # Keep the original export intact and checksum only the archived files.
    with tempfile.TemporaryDirectory() as directory:
        sums_file = Path(directory) / source.name / 'SHA256SUMS'
        sums_file.parent.mkdir()
        sums = []
        for path in paths:
            if path.is_file():
                with path.open('rb') as stream:
                    digest = hashlib.file_digest(stream, 'sha256').hexdigest()
                sums.append(f'{digest}  {path.relative_to(source)}\n')
        sums_file.write_text(''.join(sums))
        # Disable recursion so directory entries cannot add excluded files back.
        members = ''.join(f'{path.relative_to(ARTIFACTS)}\0' for path in paths).encode()
        subprocess.run(['tar', '--zstd', '-cf', str(archive), '--no-recursion',
                        '-C', str(ARTIFACTS), '--null', '-T', '-',
                        '-C', directory, f'{source.name}/SHA256SUMS'], input=members, check=True)
    sums = []
    for path in sorted(destination.iterdir()):
        with path.open('rb') as stream:
            digest = hashlib.file_digest(stream, 'sha256').hexdigest()
        sums.append(f'{digest}  {path.name}\n')
    (destination / ('SHA256SUMS' + suffix)).write_text(''.join(sums))


if __name__ == '__main__':
    package(INPUT / 'release')
