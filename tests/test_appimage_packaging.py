import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]

class AppRunTests(unittest.TestCase):
    def test_isolates_qt_and_preserves_original_host_environment(self):
        with tempfile.TemporaryDirectory(prefix='CorpaGames package ') as temporary:
            root = pathlib.Path(temporary)
            (root/'usr/bin').mkdir(parents=True)
            (root/'usr/bin/arachnel_app').write_text('#!/bin/sh\nprintf "%s\\n" "$CORPAGAMES_HOST_PATH" "$CORPAGAMES_HOST_LD_LIBRARY_PATH" "$LD_LIBRARY_PATH" "$QT_PLUGIN_PATH" "$@"\n')
            (root/'usr/bin/arachnel_app').chmod(0o755)
            shutil.copy2(ROOT/'packaging/linux/AppRun', root/'AppRun')
            environment = os.environ.copy()
            environment.update(PATH='/usr/bin:/bin', LD_LIBRARY_PATH='/host/library', QT_QPA_PLATFORM='offscreen')
            result = subprocess.run([str(root/'AppRun'), 'argument with spaces'], env=environment,
                                    text=True, capture_output=True, check=True)
            self.assertEqual(result.stdout.splitlines(), ['/usr/bin:/bin', '/host/library',
                str(root/'usr/lib'), str(root/'usr/plugins'), 'argument with spaces'])

if __name__ == '__main__':
    unittest.main()
