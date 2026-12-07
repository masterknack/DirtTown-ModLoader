"""Keep the SDK capability names, version markers, docs, templates, and examples aligned."""
import unittest
from pathlib import Path

from scripts.sync_sdk import check_sdk_consistency


ROOT = Path(__file__).resolve().parents[2]


class SdkCapabilityTests(unittest.TestCase):
    def test_luals_declares_native_capabilities_and_sdk_is_consistent(self):
        errors = check_sdk_consistency(ROOT)
        self.assertEqual(errors, [], "\n".join(errors))
