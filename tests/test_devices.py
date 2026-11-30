"""Device selection, configuration isolation and hardware-specific packages."""
import importlib.util
import json
import os
from pathlib import Path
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

    def test_fan_apks_only_installed_for_glinet(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            apk = root / 'apk'
            apk.mkdir()
            (apk / 'luci-app-h5000m-fancontrol-2.1.3-r1.apk').write_bytes(b'fan')
            (apk / 'luci-i18n-h5000m-fancontrol-ru-1.apk.txt').write_text(
                'https://example.com/fan-ru.apk\nSKIP\n')
            (apk / 'luci-app-temp-status-1.apk').write_bytes(b'temperature')
            for device in builder.DEVICES[1:]:
                destination = root / device
                with (self.subTest(device=device), patch.object(builder, 'INPUT', root),
                      patch.object(builder.urllib.request, 'urlopen') as download):
                    builder.install_apk_packages(destination, device)
                    download.assert_not_called()
                    self.assertEqual([p.name for p in destination.iterdir()],
                                     ['luci-app-temp-status-1.apk'])
            (apk / 'luci-i18n-h5000m-fancontrol-ru-1.apk.txt').unlink()
            with patch.object(builder, 'INPUT', root):
                destination = root / 'glinet'
                builder.install_apk_packages(destination, builder.DEFAULT_DEVICE)
                self.assertTrue((destination / 'luci-app-h5000m-fancontrol-2.1.3-r1.apk').is_file())


if __name__ == '__main__':
    unittest.main()
