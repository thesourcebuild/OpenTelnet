"""
The MicroPython examples' network: a board joins the WiFi network of wifi_credentials.py (a
copy of wifi_credentials.example.py); the unix port, which has no network module, uses the
host's network.
"""

import time

JOIN_TIMEOUT_MS = 30000  # how long a board waits to join


def connect():
    """Join the network. Return the board's address, "host network" on the unix port, or
    None when the board could not join."""
    address = None
    try:
        import network
    except ImportError:
        network = None
    if network is None:
        address = "host network"
    else:
        from wifi_credentials import WIFI_PASSWORD, WIFI_SSID

        wlan = network.WLAN(network.STA_IF)
        wlan.active(True)
        if not wlan.isconnected():
            print("Joining the WiFi network ...")
            wlan.connect(WIFI_SSID, WIFI_PASSWORD)
            start = time.ticks_ms()
            while not wlan.isconnected() and \
                    time.ticks_diff(time.ticks_ms(), start) < JOIN_TIMEOUT_MS:
                time.sleep_ms(100)
        if wlan.isconnected():
            address = wlan.ifconfig()[0]
    return address
