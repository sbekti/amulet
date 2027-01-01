"""The real settings store: an update keeps what the owner saved for the radios asleep and the screen's timeout
(tests/radio_settings_harness.c)."""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parent))   # its helpers, also when run from esp32/ as tests.<module>
from test_muse_ptt_ui import FAKE_HEADERS, LINK_GC  # noqa: E402
from host_sanitizers import sanitizer_flags  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


class RadioSettings(unittest.TestCase):
    def test_saved_settings_win_over_the_defaults(self):
        with tempfile.TemporaryDirectory() as tmp:
            stage = Path(tmp)
            for source in (ROOT / 'components/muse').glob('*.h'):
                shutil.copyfile(source, stage / source.name)
            shutil.copyfile(ROOT / 'components/muse/muse_settings.c', stage / 'muse_settings.c')
            shutil.copyfile(ROOT / 'tests/muse_ptt_ui_fakes.h', stage / 'muse_ptt_ui_fakes.h')
            for name in FAKE_HEADERS:
                p = stage / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_text('#include "muse_ptt_ui_fakes.h"\n')
            (stage / 'sdkconfig.h').write_text('#define CONFIG_MUSE_DEFAULT_VOLUME 20\n#define CONFIG_MUSE_CHARM_UI 1\n')
            exe = str(stage / 'radio')
            subprocess.run([*shlex.split(os.environ.get('CC', 'cc')), '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-parameter', '-Wno-unused-function', '-ffunction-sections', '-fdata-sections',
                            *LINK_GC, *sanitizer_flags(), '-include', str(ROOT / 'tests/host_compat.h'), '-I', tmp,
                            str(ROOT / 'tests/radio_settings_harness.c'), '-o', exe], check=True)
            run = subprocess.run([exe], capture_output=True, text=True,
                                 env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0:halt_on_error=1'})
            self.assertEqual(run.returncode, 0, run.stderr)
            self.assertIn('PASS radio settings', run.stdout)


if __name__ == '__main__':
    unittest.main()
