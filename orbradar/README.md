# ORB RADAR

A real treasure hunt for TFN OS (round AMOLED boards first, all kinds work). From the concept of a radar that finds
7 hidden orbs.

- **LIVE**: the board scans Bluetooth LE (`tfn/ble_scan.h`) for beacons named `ORB-1` .. `ORB-7`. Each orb shows
  as a ring at its distance (from the signal strength: about +-30 %, no direction). Walk where the ring gets smaller.
  Stay next to an orb for about a second: it counts as found (the found orbs are saved until NEW HUNT).
- **DEMO**: 7 virtual orbs in a field of 120 m, with their direction on a sweep radar. Tilt the board to walk.
- **TRACKERS**: a check for an item tracker hidden on you or in your car, with no phone and no GPS. The board hears
  each Apple Find My tag (AirTag, the accessories of the network, AirPods away from their owner), Tile, Samsung
  SmartTag, the tags of the Google Find Hub network and the DULT tags (the classifier: `libs/trktag/trktag.h`). The
  radar turns with you (heading up; the gold mark on the rim is where you faced when the mode opened). Each tracker is
  first a dashed ring at its distance (from its signal). Walk a short loop (a few metres in two directions): the
  steps of the pedometer and the turns of the gyro give your path, a fit of the signals along it gives each tracker a
  place (a dot; the glow round it is the doubt). Red: the tag says it is away from its owner (the kind a stalker
  uses); grey: its owner is near; amber: the tag does not say. A tracker not heard for 10 s fades, after 60 s it goes
  (an AirTag changes its address: about each 15 min near its owner, each 24 h away). The fit: `orb_trk.c`
  (the log-distance path loss, P0 fitted for each place of a 0.5 m grid); its test: `tests/unit/test_orb_trk.c`.
  Limits: the signal through a body or a car changes by 10 dB and more, so a place is a hint of where to look, not
  a point; the gyro can drift a few degrees a minute; the scan hears a tag about each 2 s.
- Tap the radar: the range (15, 30, 60 m; TRACKERS: 5, 10, 20 m). The settings panel: MODE, SOUND, NEW HUNT.
- The console: `ble adv 15` lists the trackers that the board hears in 15 s (their kind, address, signal).

## The orbs

- An ESP32 board with BLE: flash `beacon/orb_beacon.ino` (set `ORB` to 1 .. 7).
- Or a phone: a BLE advertiser app (for example nRF Connect, ADVERTISER) with the device name `ORB-3`.
- Or a Linux PC: `bluetoothctl`, then `menu advertise`, `name ORB-1`, `back`, `advertise on`.

## Build

```
python sdk/tools/sdk_pack.py --kinds am175 --no-zip --out build_dev/sdkpack/tfn-sdk
python build_dev/sdkpack/tfn-sdk/tools/tfn_app.py build apps/orbradar --kinds am175 --sdk build_dev/sdkpack/tfn-sdk \
    --out build_dev/apps --push <board ip>
```

The app needs a firmware with the raw reports of the BLE scan (ABI rev 39 or newer).
