"""Device selection, configuration isolation and hardware-specific packages."""
import importlib.util
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('device_builder', ROOT / 'scripts/builder.py')
builder = importlib.util.module_from_spec(spec)
spec.loader.exec_module(builder)


class DeviceProfiles(unittest.TestCase):
    def test_supported_profiles_select_exactly_one_device(self):
        for device in builder.DEVICES:
            with self.subTest(device=device), patch.dict(os.environ, ROUTERFW_DEVICE=device):
                lock = builder.load_lock()
                self.assertEqual(lock['device'], device)
                self.assertEqual(lock['target'], 'mediatek/filogic')
                settings = builder.requested_config()
                selected = [key for key, value in settings.items()
                            if key.startswith('CONFIG_TARGET_mediatek_filogic_DEVICE_')
                            and value == 'y']
                self.assertEqual(selected, ['CONFIG_TARGET_mediatek_filogic_DEVICE_' + device])
                self.assertEqual(settings['CONFIG_PACKAGE_kmod-hwmon-pwmfan'],
                                 'y' if device == builder.DEFAULT_DEVICE else 'n')
                self.assertEqual(settings['CONFIG_PACKAGE_kmod-amneziawg'], 'y')

    def test_default_device_and_unknown_device(self):
        with patch.dict(os.environ, ROUTERFW_DEVICE=''):
            self.assertEqual(builder.load_lock()['device'], builder.DEFAULT_DEVICE)
        for device in ('cudy_tr3000', '../cudy_tr3000-v1', 'unsupported'):
            with self.subTest(device=device), patch.dict(os.environ, ROUTERFW_DEVICE=device):
                with self.assertRaisesRegex(RuntimeError, 'Supported mediatek/filogic devices'):
                    builder.load_lock()

    def test_switching_device_requires_reset_before_reusing_sources(self):
        with tempfile.TemporaryDirectory() as directory:
            stamp = Path(directory) / 'stamp.json'
            stamp.write_text(json.dumps({'inputs': builder.source_inputs(),
                                         'device': builder.DEFAULT_DEVICE}))
            lock = builder.load_lock()
            lock['device'] = 'cudy_tr3000-v1'
            with patch.object(builder, 'STAMP', stamp), patch.object(builder, 'repo_state') as state:
                with self.assertRaisesRegex(RuntimeError, 'Selected device changed.*reset-sources'):
                    builder.prepare(lock)
                state.assert_not_called()

    def test_custom_config_cannot_enable_another_device(self):
        lock = builder.load_lock()
        lock['device'] = 'cudy_tr3000-v1'
        settings = builder.requested_config(lock['device'])
        settings['CONFIG_TARGET_mediatek_filogic_DEVICE_glinet_gl-mt3600be'] = 'y'
        with patch.object(builder, 'requested_config', return_value=settings):
            with self.assertRaisesRegex(RuntimeError, 'Select exactly one device'):
                builder.configure(lock)

    def test_fan_apks_select_glinet_in_descriptors(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            apk = root / 'apk'
            apk.mkdir()
            for descriptor in (ROOT / 'apk').glob('*h5000m-fancontrol*.apk.txt'):
                lines = descriptor.read_text().splitlines()
                self.assertEqual(lines[2], builder.DEFAULT_DEVICE)
                (apk / descriptor.name).write_text(lines[0] + '\nSKIP\n' + lines[2] + '\n')
            (apk / 'luci-app-temp-status-1.apk').write_bytes(b'temperature')
            for device in builder.DEVICES:
                destination = root / device
                with (self.subTest(device=device), patch.object(builder, 'INPUT', root),
                      patch.object(builder.urllib.request, 'urlopen',
                                   side_effect=lambda *a, **k: io.BytesIO(b'fan')) as download):
                    builder.install_apk_packages(destination, device)
                self.assertEqual(download.call_count, 2 if device == builder.DEFAULT_DEVICE else 0)
                self.assertEqual(len(list(destination.iterdir())),
                                 3 if device == builder.DEFAULT_DEVICE else 1)

    def test_file_and_package_layers_override_common_and_isolate_devices(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for name in ('files', 'packages'):
                common = root / name
                (common / 'etc').mkdir(parents=True)
                (common / 'etc/shared').write_text('common')
                (common / 'etc/override').write_text('common')
                for device in builder.DEVICES:
                    specific = common / 'devices' / device / 'etc'
                    specific.mkdir(parents=True)
                    (specific / 'override').write_text(device)
                    (specific / device).write_text(device)
                    (specific.parent / '.gitkeep').touch()
                for device in builder.DEVICES:
                    destination = root / 'output' / name / device
                    with self.subTest(name=name, device=device), patch.object(builder, 'INPUT', root):
                        builder.copy_inputs(name, destination, device)
                    self.assertEqual((destination / 'etc/shared').read_text(), 'common')
                    self.assertEqual((destination / 'etc/override').read_text(), device)
                    self.assertEqual(sorted(p.name for p in (destination / 'etc').iterdir()),
                                     sorted(['shared', 'override', device]))
                    self.assertFalse((destination / 'devices').exists())
                    self.assertFalse((destination / '.gitkeep').exists())

    def test_board_defaults_keep_hostnames_separate(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for device in builder.DEVICES:
                destination = root / device
                builder.copy_inputs('files', destination, device)
                with patch.object(builder, 'run'):
                    builder.install_uci_defaults(destination / 'etc/uci-defaults', device)
                hostname = 'Beryl7' if device == builder.DEFAULT_DEVICE else 'TR3000'
                # Board defaults supply config_generate without modifying restored UCI.
                stubs = '''
board_config_update() { :; }
board_config_flush() { :; }
ucidef_set_hostname() { printf 'hostname=%s\\n' "$1"; }
ucidef_set_interface() { printf '%s\\n' "$*"; }
uci() { echo 'Unexpected write to restored settings' >&2; exit 1; }
'''
                for name, expected in (
                    ('97-hostname', 'hostname=' + hostname),
                    ('99-local-settings', 'lan protocol static ipaddr 192.168.69.1 netmask 255.255.255.0'),
                ):
                    with self.subTest(device=device, script=name):
                        script = destination / 'etc/board.d' / name
                        subprocess.run(['/bin/sh', '-n', str(script)], check=True)
                        program = script.read_text().replace('. /lib/functions/uci-defaults.sh', ':')
                        output = subprocess.check_output(['/bin/sh', '-c', stubs + program], text=True)
                        self.assertEqual(output.strip(), expected)
                        self.assertFalse((destination / 'etc/uci-defaults' / name).exists())

    def test_uci_layers_override_common(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            scripts = root / 'uci-defaults'
            scripts.mkdir()
            (scripts / '99-test').write_text('#!/bin/sh\nexit 1\n')
            specific = scripts / 'devices' / builder.DEFAULT_DEVICE
            specific.mkdir(parents=True)
            (specific / '99-test').write_text('#!/bin/sh\nexit 0\n')
            with patch.object(builder, 'INPUT', root), patch.object(builder, 'run'):
                builder.install_uci_defaults(root / 'merged')
            self.assertEqual((root / 'merged/99-test').read_text(), '#!/bin/sh\nexit 0\n')

    def test_patch_layers_for_openwrt_feeds_and_kernel(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            for section in ('openwrt', 'feeds/luci', 'kernel'):
                common = root / 'patches' / section
                common.mkdir(parents=True)
                (common / '100-common.patch').touch()
                (common / '200-override.patch').touch()
                for device in builder.DEVICES:
                    specific = root / 'patches/devices' / device / section
                    specific.mkdir(parents=True)
                    (specific / '200-override.patch').write_text(device)
                    (specific / '300-specific.patch').write_text(device)
                for device in builder.DEVICES:
                    with self.subTest(section=section, device=device), patch.object(builder, 'INPUT', root):
                        patches = builder.patch_files(section, device)
                        self.assertEqual([p.name for p in patches],
                                         ['100-common.patch', '200-override.patch', '300-specific.patch'])
                        self.assertEqual(patches[0].parent, common)
                        self.assertTrue(all(p.read_text() == device for p in patches[1:]))
                        with patch.object(builder, 'run') as run:
                            builder.apply_patches(section, root / 'source', device)
                        self.assertEqual(run.call_count, 6)
                        self.assertEqual([call.args[-1] for call in run.call_args_list[::2]], patches)

    def test_prepare_uses_selected_device_for_every_input(self):
        for device in builder.DEVICES:
            with self.subTest(device=device), tempfile.TemporaryDirectory() as directory:
                root = Path(directory)
                inputs = root / 'inputs'
                source = root / 'openwrt'
                source.mkdir()
                lock = builder.load_lock()
                lock['device'] = device
                lock['feeds'] = []
                for name, relative, text in (
                    ('packages', 'example/Makefile', 'package'),
                    ('files', 'etc/example', 'overlay'),
                    ('apk', 'example.apk', 'apk'),
                    ('uci-defaults', '99-example', '#!/bin/sh\nexit 0\n'),
                    ('patches', 'kernel/900-example.patch', 'kernel patch'),
                ):
                    path = inputs / name / 'devices' / device / relative
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text(text)

                def checkout(*args):
                    series = '.'.join(lock['kernel']['version'].split('.')[:2])
                    kernel = source / f'target/linux/generic/kernel-{series}'
                    kernel.parent.mkdir(parents=True)
                    kernel.write_text(f'LINUX_VERSION-{series} = {lock["kernel"]["version"][len(series):]}\n')
                    (source / 'target/linux/mediatek').mkdir()

                with (patch.multiple(builder, INPUT=inputs, WORK=root, SOURCE=source,
                                     STAMP=source / 'stamp.json'),
                      patch.object(builder, 'checkout', side_effect=checkout),
                      patch.object(builder, 'check_reference'),
                      patch.object(builder, 'repo_state', return_value={}),
                      patch.object(builder, 'run')):
                    builder.prepare(lock)
                for relative, expected in (
                    ('package/local/example/Makefile', 'package'),
                    ('files/etc/example', 'overlay'), ('apk/example.apk', 'apk'),
                    ('files/etc/uci-defaults/99-example', '#!/bin/sh\nexit 0\n'),
                ):
                    self.assertEqual((source / relative).read_text(), expected)
                patches = list((source / 'target/linux/mediatek').glob('patches-*/9999-routerfw-900-example.patch'))
                self.assertEqual(len(patches), 1)
                self.assertEqual(patches[0].read_text(), 'kernel patch')



if __name__ == '__main__':
    unittest.main()
