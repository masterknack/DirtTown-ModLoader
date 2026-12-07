"""Keep the SDK capability names aligned with the native Lua host."""
import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class SdkCapabilityTests(unittest.TestCase):
    def test_luals_declares_native_capabilities(self):
        source = (ROOT / 'src/hook/script_host.cpp').read_text(encoding='utf-8')
        native = set(re.findall(r'strcmp\(cap, "([a-z0-9_]+)"\)', source))
        self.assertIn('logging', native)

        luals = (ROOT / 'sdk/lua/dt.lua').read_text(encoding='utf-8')
        declaration = next(line for line in luals.splitlines() if line.startswith('---@param capability '))
        documented = set(re.findall(r'"([a-z0-9_]+)"', declaration))
        self.assertSetEqual(native, documented)
