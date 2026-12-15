#!/usr/bin/env python3
"""ASAN regression: copying a new snapshot with unchanged seq/ts must not leave
temperature group device IDs pointing into freed snapshot storage."""
import os
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PREVIEW = ROOT / 'tools/preview'
BUILD = PREVIEW / 'build-sanitize'

def main():
    for path in (ROOT / 'build/config/sdkconfig.h', PREVIEW / 'lv_kconfig_host.h', PREVIEW / 'pair_msgs.h'):
        if not path.exists():
            raise SystemExit(f'missing {path}; run bash tools/preview/run.sh first')
    env = dict(os.environ)
    env.setdefault('DEVELOPER_DIR', '/Library/Developer/CommandLineTools')
    subprocess.run([
        'cmake', '-S', str(PREVIEW), '-B', str(BUILD),
        '-DUI_DEVICE_CONFIG=' + str(ROOT / 'build/config/sdkconfig.h'),
        '-DCMAKE_BUILD_TYPE=RelWithDebInfo',
        '-DCMAKE_C_FLAGS_RELWITHDEBINFO=-O1 -g',
        '-DFNOS_PREVIEW_SANITIZE=ON',
    ], env=env, check=True)
    subprocess.run(['cmake', '--build', str(BUILD), '--target', 'preview', '-j8'],
                   env=env, check=True)
    run_env = {k: v for k, v in env.items()
               if not k.startswith('PREVIEW_') and k != 'KK_PALETTE'}
    run_env.update(
        PREVIEW_TEMP_REUSE='1',
        ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',
        UBSAN_OPTIONS='halt_on_error=1',
    )
    with tempfile.TemporaryDirectory(prefix='fnos-temp-reuse-') as out:
        result = subprocess.run([str(BUILD / 'preview'), out], env=run_env,
                                capture_output=True, text=True, timeout=60)
    print(result.stdout, end='')
    if result.stderr:
        print(result.stderr, end='')
    passed = 'same-frame snapshot copies keep temperature groups valid PASS' in result.stdout
    if result.returncode != 0 or not passed:
        raise SystemExit(1)
    print('temp group snapshot reuse: PASS')

if __name__ == '__main__':
    main()
