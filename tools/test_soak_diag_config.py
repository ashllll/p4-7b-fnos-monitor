#!/usr/bin/env python3
"""Property regressions for the production FNOS_SOAK_DIAG default."""
import random
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SYMBOL = 'FNOS_SOAK_DIAG'
KCONFIG = ROOT / 'components/fnos_monitor/Kconfig'
DEFAULTS = ROOT / 'sdkconfig.defaults'
MAIN = ROOT / 'main/main.cpp'


def kconfig_bool_default(text, symbol):
    lines = text.splitlines()
    for index, line in enumerate(lines):
        stripped = line.strip()
        if not re.match(r'^config\s+' + re.escape(symbol) + r'\s*$', stripped):
            continue
        indent = len(line) - len(line.lstrip())
        kind = None
        default = None
        for body in lines[index + 1:]:
            body_stripped = body.strip()
            if not body_stripped:
                continue
            if len(body) - len(body.lstrip()) <= indent:
                break
            if body_stripped.split()[0] in ('bool', 'tristate'):
                kind = body_stripped.split()[0]
            elif body_stripped.startswith('default '):
                value = body_stripped.split()[1]
                if value in ('y', 'n'):
                    default = value
        if kind != 'bool':
            raise ValueError('missing bool Kconfig entry: ' + symbol)
        return default or 'n'
    raise ValueError('missing Kconfig entry: ' + symbol)


def sdkconfig_bool(text, symbol):
    pattern = re.compile(r'^CONFIG_' + re.escape(symbol) + r'\s*=\s*([yn])\s*(?:#.*)?$')
    unset = re.compile(r'^#\s*CONFIG_' + re.escape(symbol) + r'\s+is not set\s*$')
    value = None
    for line in text.splitlines():
        stripped = line.strip()
        match = pattern.match(stripped)
        if match:
            value = match.group(1)
        elif unset.match(stripped):
            value = 'n'
    return value


def effective_bool(kconfig_text, defaults_text, local_text, symbol):
    value = kconfig_bool_default(kconfig_text, symbol)
    for override in (defaults_text, local_text):
        if override is not None:
            setting = sdkconfig_bool(override, symbol)
            if setting is not None:
                value = setting
    return value


class SoakDiagConfig(unittest.TestCase):
    def test_production_defaults_disable_soak_diag(self):
        kconfig = KCONFIG.read_text(encoding='utf-8')
        defaults = DEFAULTS.read_text(encoding='utf-8')
        self.assertEqual(kconfig_bool_default(kconfig, SYMBOL), 'n')
        self.assertIn(sdkconfig_bool(defaults, SYMBOL), (None, 'n'))
        self.assertEqual(effective_bool(kconfig, defaults, None, SYMBOL), 'n')
        # The diagnostic branch stays implemented and guarded for opt-in builds.
        main = MAIN.read_text(encoding='utf-8')
        self.assertIn('CONFIG_FNOS_SOAK_DIAG', main)
        self.assertIn('FNOS_DIAG {', main)

    def test_explicit_enable_path_still_works(self):
        kconfig = KCONFIG.read_text(encoding='utf-8')
        defaults = DEFAULTS.read_text(encoding='utf-8')
        self.assertEqual(effective_bool(kconfig, defaults, 'CONFIG_FNOS_SOAK_DIAG=y\n', SYMBOL), 'y')
        self.assertEqual(effective_bool(kconfig, '', 'CONFIG_FNOS_SOAK_DIAG=y\n', SYMBOL), 'y')
        self.assertEqual(effective_bool(kconfig, '', '# CONFIG_FNOS_SOAK_DIAG is not set\n', SYMBOL), 'n')

    def test_generated_kconfig_and_override_precedence(self):
        rng = random.Random(125)
        for _ in range(200):
            default = rng.choice(['y', 'n', None])
            default_line = '' if default is None else '        default %s\n' % default
            kconfig = 'menu "fixture"\n'
            if rng.random() < 0.5:
                kconfig += ('    config FNOS_SOAK_DIAG_EXTRA\n'
                            '        bool "other"\n        default y\n\n')
            kconfig += (
                '    config FNOS_SOAK_DIAG\n'
                '        bool "fixture"\n'
                + default_line
                + '        help\n            fixture help\n\n'
                'endmenu\n'
            )
            expected_kconfig = default or 'n'
            self.assertEqual(kconfig_bool_default(kconfig, SYMBOL), expected_kconfig)

            expected = expected_kconfig
            overrides = []
            for source in ('defaults', 'local'):
                choice = rng.choice(['absent', 'y', 'n', 'unset', 'duplicate'])
                if choice == 'y':
                    text = 'CONFIG_FNOS_SOAK_DIAG=y\n'
                    expected = 'y'
                elif choice == 'n':
                    text = 'CONFIG_FNOS_SOAK_DIAG=n\n'
                    expected = 'n'
                elif choice == 'unset':
                    text = '# CONFIG_FNOS_SOAK_DIAG is not set\n'
                    expected = 'n'
                elif choice == 'duplicate':
                    order = rng.choice(['yn', 'ny'])
                    text = 'CONFIG_FNOS_SOAK_DIAG=%s\nCONFIG_FNOS_SOAK_DIAG=%s\n' % (order[0], order[1])
                    expected = order[1]
                else:
                    text = rng.choice(['', '# CONFIG_FNOS_SOAK_DIAG=y\n', 'CONFIG_FNOS_SOAK_DIAG_EXTRA=y\n'])
                overrides.append(text)
            self.assertEqual(
                effective_bool(kconfig, overrides[0], overrides[1], SYMBOL), expected,
                (default, overrides))

    def test_malformed_kconfig_rejected(self):
        with self.assertRaises(ValueError):
            kconfig_bool_default('menu "fnOS monitor"\n    config OTHER\n        bool "x"\n        default y\nendmenu\n', SYMBOL)
        with self.assertRaises(ValueError):
            kconfig_bool_default('    config FNOS_SOAK_DIAG\n        int "not bool"\n        default 1\n', SYMBOL)


if __name__ == '__main__':
    unittest.main(verbosity=2)
