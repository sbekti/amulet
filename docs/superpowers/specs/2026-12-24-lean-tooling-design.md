# Leaner dev tooling

Fewer parts to maintain, and nothing installed on the bench host. One developer, one computer, one user of the charm at a time.

## Why

- Two programs shared the charm's console: `benchd` on the bench host for USB, and a bridge here for Wi-Fi. `benchd` also started, stopped,
  locked and replaced itself. It crashed twice, and nothing restarted it.
- The bench host is someone's laptop. It held a Python environment, copies of the tools and images, and the only copy of the PPK2's
  overcurrent guard.

## Design

- **One bridge.** `bridge.py` shares both links on this computer, as systemd user services. For USB it sends `pipe.py` through SSH as an
  argument, and the bench host's Python runs it under systemd. It passes bytes on and waits out a reset that takes the board off USB.
- **Flash and backup** run in a systemd `RuntimeDirectory` on the bench host, which is deleted however they end, with Espressif's standalone
  esptool. They have their own unit, and the bridge doesn't start a pipe while it runs: a console command can't interrupt a flash.
- **PPK2 sessions** (`amulet power start` and `stop`) are the one thing that stays on the bench host, for as long as they last. The PPK2 is
  then the charm's only supply, so a session must outlive SSH and a logout. The guard is ready before the output turns on.
- **Dependencies:** Bash, SSH, systemd, Docker and Python's standard library here. Everything else is in the build image, or is a pinned
  download with a checksum: esptool, `ppk2-api` and pyserial.
- **One command drives the charm at a time,** with a lock file here.

## Considered

- ser2net: [a client that stops reading stops all the others](https://github.com/cminyard/ser2net/blob/master/ser2net.yaml.5), and it has to
  be installed.
- socat in place of `pipe.py`: it ends when a reset takes the board off USB, and loses the boot log.
- esptool here, through the network: it [doesn't support USB-Serial/JTAG that way](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/remote-serial-ports.html).
- labgrid: for many boards and users.
- `write-flash --diff-with`: saves about 7 s of 21, but needs a copy of each slot's last image.

## Limits

- If SSH stalls, the pipe stops reading the board, and the firmware drops what waits longer than 0.2 s. After 15 s the link ends.
- The bench host's systemd must be allowed to use USB ports. A new group reaches it only once its user has logged out everywhere.
  `amulet doctor` checks this.
