# WIRELESS RADAR

The radio sources around you on one radar, with no phone and no GPS, for thinG OS (round AMOLED boards first, all
kinds work). The look of WIRELESS RADAR: a teal radar with its grid, its range rings and a sweep; each source is a glowing
blip with the icon of its layer. The radar turns with you (heading up; the orange mark on the rim is where you faced
when the app opened; the white dots are your walk).

## The layers

Each layer has its colour and its icon, and the page LAYERS turns it on or off (all three are on at the first open;
the choice is saved). Only the radios of the layers that are on run: the Bluetooth scan for TRACKERS and BLE, the
WiFi scans for WI-FI.

- **TRACKERS** (orange, a tag): a check for an item tracker hidden on you or in your car. Apple Find My (AirTag, the
  accessories of the network, AirPods away from their owner), Tile, Samsung SmartTag, the Google Find Hub network and
  the DULT tags (the classifier: `libs/trktag/trktag.h`). Red with a pulse: the tag says that it is away from its
  owner (the kind that a stalker uses); grey: its owner is near. The bottom of the radar shows the nearest tracker.
- **BLE** (blue, the Bluetooth rune): every other Bluetooth LE device that advertises: phones, watches, earbuds,
  beacons, computers. The label is the advertised name, else a guess from the data (Apple Continuity: AirPods, Apple
  Watch, AirPlay, an iPhone hotspot, ...; Microsoft CDP and Swift Pair; Google Fast Pair; iBeacon and Eddystone; the
  appearance; the name of a common company), else the end of the address (`orb_ble.c`, its test
  `tests/unit/test_orb_ble.c`). A phone changes its random address about each 15 min: it then shows as a new device,
  and the old one goes 60 s after its last packet.
- **WI-FI** (violet, the arcs): the access points, by their BSSID, with the network name (`(hidden)` for a hidden
  one), the channel and the security. A white ring: the access point of the board. The board scans with
  `wifi_scan_aps()` (ABI rev 40): an active scan (at most 120 ms on each channel, back on the channel of the router
  between the channels: about 2.3 s), a new one 1 s after the end of the last; the connection of the board and its
  web server keep working.

The radar draws at most 14 sources: TRACKERS first, then WI-FI and BLE, the nearest first in each layer (a tracker
away from its owner and the chosen source always show); the rest are in the list.

## The pages and the touch

- A swipe to the side: **RADAR** (the map), **LIST** (every source, the nearest first: its blip, its label, its
  state, the distance and the signal; drag it up and down) and **LAYERS** (the switches, with the count of each
  layer). The page dots under the title show the page.
- A tap on a source (a blip on the radar, a row of the list): its details at the bottom (the type, the signal, the
  distance, the address), and a white ring round its blip. A tap on the empty radar: the range (5, 10, 20, 40 m).
- The settings panel (a pull down from the top): PAGE, the three layers, SOUND.

## The places

Each source is first a dashed ring at its distance (from its signal, with the path loss of its layer). Walk a short
loop (a few metres in two directions): the steps of the pedometer and the turns of the gyro give your path, a fit of
the signals along it gives each source a place (a blip; the glow round it is the doubt). The fit: `orb_trk.c` (the
log-distance path loss, P0 fitted for each cell of a 0.5 m grid, a few rows in each frame); its test:
`tests/unit/test_orb_trk.c`. A source not heard for 10 s fades, after 60 s it goes.

## The limits

- **Wi-Fi: 2.4 GHz only.** The ESP32-S3 has no 5 GHz radio: the 5 GHz networks of a router do not show (its 2.4 GHz
  network does). An access point is heard once in each scan (about each 3.5 s), so its place needs a longer walk.
- **Bluetooth: LE only.** The ESP32-S3 has no Bluetooth Classic: old headsets, car kits and speakers that only speak
  Classic do not show. The scan is passive (no scan request): a name that a device sends only in its scan response
  does not show; its type guess does.
- The signal through a body, a wall or a car changes by 10 dB and more: a place is a hint of where to look, not a
  point. The gyro can drift a few degrees a minute.
- The console: `ble adv 15` lists the trackers that the board hears in 15 s (their kind, address, signal).

## Build

```
python sdk/tools/sdk_pack.py --kinds am175 --no-zip --out build_dev/sdkpack/tfn-sdk
python build_dev/sdkpack/tfn-sdk/tools/tfn_app.py build apps_gos/orbradar --kinds am175 --sdk build_dev/sdkpack/tfn-sdk \
    --out build_dev/apps --push <board ip>
```

The app needs a firmware with the access point scans of an app (ABI rev 40 or newer).
