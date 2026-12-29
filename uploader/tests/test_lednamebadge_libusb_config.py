from unittest import TestCase
from unittest.mock import MagicMock

import usb.core

from lednamebadge import WriteLibUsb


class Test(TestCase):
    def test_configured_device_is_left_alone(self):
        # The open-source firmware has a serial interface held by a kernel driver;
        # set_configuration() then fails with "Resource busy".
        dev = MagicMock()
        dev.set_configuration.side_effect = usb.core.USBError("Resource busy", errno=16)
        WriteLibUsb._ensure_configured(dev)
        dev.set_configuration.assert_not_called()

    def test_unconfigured_device_gets_configured(self):
        dev = MagicMock()
        dev.get_active_configuration.side_effect = usb.core.USBError("Configuration not set")
        WriteLibUsb._ensure_configured(dev)
        dev.set_configuration.assert_called_once_with()

    def test_failure_to_configure_is_reported(self):
        dev = MagicMock()
        dev.get_active_configuration.side_effect = usb.core.USBError("Configuration not set")
        dev.set_configuration.side_effect = usb.core.USBError("Access denied", errno=13)
        with self.assertRaises(usb.core.USBError):
            WriteLibUsb._ensure_configured(dev)
