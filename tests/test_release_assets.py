import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent.parent


class ReleaseAssets(unittest.TestCase):
    def test_native_packaging_and_checksums(self):
        for device in ('glinet_gl-mt3600be', 'cudy_tr3000-v1', 'cudy_tr3000-256mb-v1'):
            with self.subTest(device=device):
                self.check_native_packaging_and_checksums(device)

    def check_native_packaging_and_checksums(self, device):
        lock = json.loads((ROOT / 'openwrt.lock.json').read_text())
        lock['device'] = device
        suffix = '' if device == 'glinet_gl-mt3600be' else '-' + device
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            inputs = root / 'inputs'
            inputs.mkdir()
            (inputs / 'openwrt.lock.json').write_text(json.dumps(lock))
            artifacts = root / 'artifacts'
            export = artifacts / (lock['release'] + suffix)
            target = export / 'bin/targets' / lock['target']
            target.mkdir(parents=True)
            image = f'openwrt-{lock["device"]}-squashfs-sysupgrade.bin'
            images = [image, f'openwrt-{lock["device"]}-initramfs-kernel.bin',
                      f'openwrt-{lock["device"]}-squashfs-factory.bin']
            for name in images:
                (target / name).write_bytes(b'test firmware\n')
            target_sums = ''.join(
                f'{hashlib.sha256((target / name).read_bytes()).hexdigest()}  {name}\n'
                for name in images)
            (target / 'sha256sums').write_text(target_sums)
            (export / 'openwrt.lock.json').write_text(json.dumps(lock))
            (export / 'build-manifest.json').write_text('{}\n')
            (export / 'kernel.config').write_text('CONFIG_TEST=y\n')
            packages = target / 'packages'
            packages.mkdir()
            (packages / 'kmod-test.apk').write_bytes(b'test kernel module\n')
            original_sums = ''.join(
                f'{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(export)}\n'
                for path in sorted(export.rglob('*')) if path.is_file())
            (export / 'SHA256SUMS').write_text(original_sums)
            env = dict(os.environ, ROUTERFW_INPUT_DIR=str(inputs),
                       ROUTERFW_ARTIFACTS_DIR=str(artifacts), ROUTERFW_DEVICE=lock['device'])
            command = [sys.executable, str(ROOT / 'scripts/release-assets.py')]
            subprocess.run(command, env=env, check=True)
            release = inputs / 'release'
            self.assertTrue((release / f'build-manifest{suffix}.json').is_file())
            for line in (release / ('SHA256SUMS' + suffix)).read_text().splitlines():
                digest, filename = line.split('  ', 1)
                self.assertEqual(digest, hashlib.sha256((release / filename).read_bytes()).hexdigest())
            for name in images:
                self.assertEqual((release / name).read_bytes(), b'test firmware\n')
            archive = next(release.glob('*.tar.zst'))
            unpacked = root / 'unpacked'
            unpacked.mkdir()
            subprocess.run(['tar', '-xf', str(archive), '-C', str(unpacked)], check=True)
            archived = unpacked / export.name
            self.assertFalse((archived / 'build-manifest.json').exists())
            self.assertFalse((archived / 'bin/targets' / lock['target'] / 'sha256sums').exists())
            for name in images:
                self.assertFalse((archived / 'bin/targets' / lock['target'] / name).exists())
            self.assertEqual((archived / 'kernel.config').read_text(), 'CONFIG_TEST=y\n')
            self.assertEqual((archived / packages.relative_to(export) / 'kmod-test.apk').read_bytes(),
                             b'test kernel module\n')
            checked = set()
            for line in (archived / 'SHA256SUMS').read_text().splitlines():
                digest, filename = line.split('  ', 1)
                self.assertEqual(digest, hashlib.sha256((archived / filename).read_bytes()).hexdigest())
                checked.add(filename)
            self.assertEqual(checked, {str(path.relative_to(archived))
                                      for path in archived.rglob('*')
                                      if path.is_file() and path.name != 'SHA256SUMS'})
            self.assertEqual((export / 'SHA256SUMS').read_text(), original_sums)
            self.assertEqual((target / 'sha256sums').read_text(), target_sums)
            for name in images:
                self.assertTrue((target / name).is_file())
            # A rerun must not accidentally include an old SHA256SUMS in new sums.
            result = subprocess.run(command, env=env, capture_output=True)
            self.assertNotEqual(result.returncode, 0)


if __name__ == '__main__':
    unittest.main()
