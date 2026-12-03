"""Exercise the production SDK downloader with an offline curl stub."""
import io
import os
import platform
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[1]


class SdkDownloadTest(unittest.TestCase):
    def download(self, version, available_tag):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            archive = root / 'sdk.tar.gz'
            with tarfile.open(archive, 'w:gz') as tar:
                content = b'# offline package fixture\n'
                entry = tarfile.TarInfo('sdk/lib/cmake/smrcore_sdk/smrcore_sdkConfig.cmake')
                entry.size = len(content)
                tar.addfile(entry, io.BytesIO(content))
            curl = root / 'curl'
            curl.write_text('''#!/usr/bin/env python3
import os, pathlib, shutil, sys
args = sys.argv[1:]
url = next(x for x in args if x.startswith('https://'))
with open(os.environ['SDK_URL_LOG'], 'a') as log:
    log.write(url + '\\n')
expected = '/'+os.environ['AVAILABLE_TAG']+'/smrcore_sdk-cpp-linux-'+os.environ['SDK_TEST_ARCH']+'-v'+os.environ['SDK_VERSION']+'.tar.gz'
if not url.endswith(expected):
    sys.exit(22)
if '-o' in args:
    shutil.copyfile(os.environ['SDK_FIXTURE'], args[args.index('-o')+1])
''')
            curl.chmod(0o755)
            log = root / 'urls.txt'
            sdk = root / 'installed'
            sdk.mkdir()
            sentinel = sdk / 'previous-install'
            sentinel.write_text('unchanged until a valid download exists')
            arch = {'x86_64': 'x86_64', 'amd64': 'x86_64',
                    'aarch64': 'aarch64', 'arm64': 'aarch64'}.get(platform.machine())
            if platform.system() != 'Linux' or arch is None:
                self.skipTest('SDK downloader supports Linux x86_64/aarch64 only')
            env = dict(os.environ, SDK_TEST_ARCH=arch,
                       SDK_VERSION=version, AVAILABLE_TAG=available_tag,
                       SDK_FIXTURE=str(archive), SDK_URL_LOG=str(log),
                       SMRCORE_PERIPHERALS_SDK_ROOT=str(sdk),
                       PATH=str(root)+os.pathsep+os.environ['PATH'])
            env.pop('SDK_RELEASE_TAG', None)
            result = subprocess.run(['bash', str(ROOT / 'scripts/download.sh')],
                                    env=env, capture_output=True, text=True)
            return (result.returncode,
                    log.read_text() if log.exists() else '',
                    (sdk / 'lib/cmake/smrcore_sdk/smrcore_sdkConfig.cmake').is_file(),
                    sentinel.exists())

    def test_exact_rc_tag_without_stable_version_fallback(self):
        code, urls, installed, previous = self.download('0.3.0-rc.2', '0.3.0-rc.2')
        self.assertEqual(code, 0)
        self.assertTrue(installed)
        self.assertFalse(previous)
        self.assertIn('/v0.3.0-rc.2/', urls)
        self.assertIn('/0.3.0-rc.2/', urls)
        self.assertNotIn('0.2.0', urls)

    def test_stable_version_remains_supported(self):
        code, _, installed, _ = self.download('0.2.0', 'v0.2.0')
        self.assertEqual(code, 0)
        self.assertTrue(installed)

    def test_invalid_version_preserves_existing_install(self):
        code, urls, installed, previous = self.download('0.3.0-rc.2/extra', 'unused')
        self.assertNotEqual(code, 0)
        self.assertEqual(urls, '')
        self.assertFalse(installed)
        self.assertTrue(previous)

    def test_missing_rc_asset_preserves_existing_install(self):
        code, urls, installed, previous = self.download('0.3.0-rc.2', 'unavailable')
        self.assertNotEqual(code, 0)
        self.assertIn('/prerelease/', urls)
        self.assertFalse(installed)
        self.assertTrue(previous)


if __name__ == '__main__':
    unittest.main()
