# SlimeVR ESP-NOW Receiver

This is a project that implements an alternative communication method for
SlimeVR trackers using the [ESPNow Protocol](https://www.espressif.com/en/solutions/low-power-solutions/esp-now) 
available on ESP devices.

## WeMos D1 Mini (ESP8266EX)

The default PlatformIO target is `d1_mini` (4 MB, COM5). Build with
`pio run -e d1_mini` and flash with `pio run -e d1_mini -t upload`.
The CH340 USB adapter provides a serial port, not USB HID. Keep `bridge.py`
running while tracking. It forwards motion to the local SlimeVR Server over
UDP on `127.0.0.1:6969`. No Wi-Fi router or additional button is needed.

1. Use [dongle-support tracker firmware](https://github.com/gorbit99/SlimeVR-Tracker-ESP/tree/dongle-support) with `USE_ESPNOW_COMMUNICATION` enabled (21-byte packets, channel 1). Regular Wi-Fi firmware does not pair.
2. Start SlimeVR Server, close other serial monitors and run `uv run bridge.py --port COM5` from this directory. Alternatively install `pyserial` and run `python bridge.py --port COM5`.
3. Press and release **RST** on the receiver twice about one second apart (within 2.5 seconds). The LED blinks for 60 seconds. Alternatively start the bridge with `--pair`.
4. During that window, quickly reset each **tracker** three times. Approve new trackers in SlimeVR if prompted. Pairings survive a reboot.

The receiver stores up to 16 MAC addresses. For manual control, stop the bridge
and open a 921600 baud serial monitor. Send `?` for status, `p` to pair or `s`
to stop pairing. Uppercase `X` clears **all** saved pairings only while pairing.

## ESP32-S2 / ESP32-S3 (USB HID)

Flash with `pio run -e slime_dongle_s2 -t upload` or
`pio run -e supermini_esp32s3 -t upload`. These boards do not need the bridge.

To use the dongle, it needs to be connected to a PC through USB. You also need
your trackers to have [compatible firmware](https://github.com/gorbit99/SlimeVR-Tracker-ESP/tree/dongle-support)
flashed onto them.

The trackers will require pairing the first time you set them up. To achieve
this, first you need to put the dongle into pairing mode by holding the button
on it for about two seconds, then reset the trackers three times in a row,
either by turning them off and on again in quick succession or by using the 
physical reset button on the tracker. If the pairing was successful, the tracker 
will blink three times.

After pairing, when you turn the tracker on from that point on, it will attempt to
connect to its saved dongle. A successful connection will be indicated by two
quick flashes on both the dongle and the tracker itself.

If everything went as expected, the tracker should now appear in the SlimeVR
server.

If you ever want to pair the tracker to a different dongle, just redo the
pairing procedure.

## Errors

In case something goes wrong, the dongle should indicate an error by flashing
its LED. Long blinks (0.5 seconds) represent a 1 bit, short blinks (0.1 seconds)
represent a 0 bit. The following error codes are currently possible:

|Code|Error|
|---|---|
|0x01|Failed to initialize ESPNow|
|0x02|Failed to add broadcast address as a sending destination|
|0x03|Failed to register a callback for receiving messages|
