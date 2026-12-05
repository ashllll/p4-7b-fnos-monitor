#!/usr/bin/env python3
"""负温度与 0°C 通道不得被当成无传感器丢掉（审计 B12）。"""
import importlib.util
import os
import sys
import tempfile
import unittest
from pathlib import Path


def load(sysfs_root):
    sys.path.insert(0, str(Path(__file__).parent / "nasscreencompanion/app/server"))
    spec = importlib.util.spec_from_file_location(
        "b12_collector",
        Path(__file__).parent / "nasscreencompanion/app/server/fnos_collector.py")
    mod = importlib.util.module_from_spec(spec)
    os.environ["FNAS_SYSFS"] = sysfs_root
    os.environ["FNAS_PROC"] = sysfs_root + "/proc"
    spec.loader.exec_module(mod)
    return mod


class NegativeTemps(unittest.TestCase):
    def test_negative_zero_and_missing_channels(self):
        with tempfile.TemporaryDirectory() as tmp:
            hw = Path(tmp) / "class" / "hwmon" / "hwmon9"
            hw.mkdir(parents=True)
            (hw / "name").write_text("nvme\n")
            (hw / "temp1_input").write_text("-5000\n")   # 冷冻房硬盘：合法负温
            (hw / "temp2_input").write_text("0\n")        # 0°C 也是合法读数
            (hw / "temp3_input").write_text("41000\n")    # 正常值
            # temp4 无 label/无文件即视为无通道：不建 temp4_input
            mod = load(tmp)
            out = mod.Collector()._temps()
            temps = sorted(e["c"] for e in out)
            self.assertEqual(temps, [-5.0, 0.0, 41.0], out)
            self.assertTrue(all("n" in e for e in out))


if __name__ == "__main__":
    unittest.main()
