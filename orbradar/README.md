# ORB RADAR

A real treasure hunt for TFN OS (round AMOLED boards first, all kinds work). From the concept of a radar that finds
7 hidden orbs.

- **LIVE**: the board scans Bluetooth LE (`tfn/ble_scan.h`) for beacons named `ORB-1` .. `ORB-7`. Each orb shows
  as a ring at its distance (from the signal strength: about +-30 %, no direction). Walk where the ring gets smaller.
  Stay next to an orb for about a second: it counts as found (the found orbs are saved until NEW HUNT).
- **DEMO**: 7 virtual orbs in a field of 120 m, with their direction on a sweep radar. Tilt the board to walk.
- Tap the radar: the range (15, 30, 60 m). The settings panel: MODE, SOUND, NEW HUNT.

## The orbs

- An ESP32 board with BLE: flash `beacon/orb_beacon.ino` (set `ORB` to 1 .. 7).
- Or a phone: a BLE advertiser app (for example nRF Connect, ADVERTISER) with the device name `ORB-3`.
- Or a Linux PC: `bluetoothctl`, then `menu advertise`, `name ORB-1`, `back`, `advertise on`.

## Build

```
python sdk/tools/mk_app.py apps/orbradar/app_orbradar.c --sym app_orbradar --name "ORB RADAR" --group GAMES \
    --kinds am175 --nosign --push <board ip> --open
```

The app needs a firmware with the BLE scan (ABI rev 36 or newer).
