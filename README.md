# thinG OS apps

The apps that we write for [thinG OS](https://github.com/RedLicorice/thinG-OS). The system repo has this repo as the
submodule `apps_gos/`. The apps that come from TFN OS are in `apps/` of the system repo.

| Folder | App | |
|---|---|---|
| [`fitness`](fitness/app_fitness.c) | FITNESS | Counts the reps of a bodyweight workout from a pocket (or by taps), times the rests, and runs a circuit |
| [`ping`](ping/README.md) | PING | Your coding agents reach you: they show a short message or ask a question, and you answer on the board (an MCP server) |
| [`orbradar`](orbradar/README.md) | WIRELESS RADAR | The trackers, the Bluetooth devices and the Wi-Fi networks near you, on a round radar |

[`plugins/ping-questions`](plugins/ping-questions/README.md) runs on your computer: the questions of OpenCode and Claude Code
show in the chat and on PING at the same time.

## The app store

The branch `gh-pages` of this repo is the store that the boards of thinG OS read:
https://redlicorice.github.io/thinG-OS-apps/store/. It is a signed list of the apps in
[`store_list.json`](store_list.json) with their app files. Most of those apps come from TFN OS; their source is in the
system repo. How to make it: `sdk/docs/store.md` of the system repo, section 7.

## Build an app

In a clone of the system repo (`git clone --recurse-submodules https://github.com/RedLicorice/thinG-OS`), after a
firmware build of the board:

```sh
python tfn.py app build "WIRELESS RADAR" --kinds am175 --nosign --push <address of the board>
```

An app file with no signature runs only when the developer mode of the board is on.

## Licence

[MIT](LICENSE)
