# thinG OS apps

The apps that we write for [thinG OS](https://github.com/RedLicorice/thinG-OS). The system repo has this repo as the
submodule `apps_gos/`. The apps that come from TFN OS are in `apps/` of the system repo.

| Folder | App | |
|---|---|---|
| [`orbradar`](orbradar/README.md) | WIRELESS RADAR | The trackers, the Bluetooth devices and the Wi-Fi networks near you, on a round radar |

## Build an app

In a clone of the system repo (`git clone --recurse-submodules https://github.com/RedLicorice/thinG-OS`), after a
firmware build of the board:

```sh
python tfn.py app build "WIRELESS RADAR" --kinds am175 --nosign --push <address of the board>
```

An app file with no signature runs only when the developer mode of the board is on.

## Licence

[MIT](LICENSE)
