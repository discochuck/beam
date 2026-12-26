# Beam

Native AirDrop and Tailnet continuity for Omarchy — a single 329 KB C++/Qt Quick binary with zero Electron/Flutter bloat, live Omarchy theme & Hyprland rounding sync, LocalSend v2 LAN discovery/transfers, and Tailscale peer discovery/Taildrop.

![Beam](screenshot.png)

## Features

- **LocalSend v2 LAN Discovery & Transfer:** Interoperates directly with iPhone, iPad, Mac, Android, and Windows LocalSend apps over UDP multicast (`224.0.0.167:53317`) and streaming HTTP (`/api/localsend/v2/*`), writing incoming files atomically via `QSaveFile`.
- **Tailscale Peer Discovery & Taildrop:** Automatically discovers online Tailnet peers via `tailscale status --json` and sends files or text snippets over Taildrop (`tailscale file cp`) or direct Tailnet LocalSend.
- **Clipboard & URL Handoff:** Press `v` to beam clipboard text or URLs; incoming `text/plain` payloads finish instantly (`204 No Content`) with 1-click **Copy** (`c`) and **Open URL**.
- **Live Omarchy Theme & Language:** Follows `~/.local/state/omarchy/current/theme/colors.toml`, Hyprland's `decoration:rounding`, and `~/.config/omarchy/language` live.
- **Agent-Drivable Headless CLI:** Every core action works without a display (`--json` output) and ships an installable agent skill (`beam skill install`).

## Keyboard Shortcuts

| Key | Action |
|---|---|
| `j` / `k` / `↑` / `↓` | Select peer |
| `Enter` | Send file(s) via `xdg-desktop-portal` |
| `v` | Send clipboard text or URL |
| `a` / `d` | Accept / Decline incoming transfer |
| `Space` | Toggle Receive mode ON / OFF |
| `r` | Refresh LAN & Tailscale peers |
| `o` / `c` | Open received folder in Folio / Copy |
| `?` / `Esc` / `Q` | Shortcuts overlay / Dismiss / Quit |

## CLI

```sh
beam peers --json
beam send ./archive.tar.zst --to studio-macbook --json
beam send "https://omarchy.org" --text --to alex-iphone --json
beam listen --auto-accept
beam status --json
beam skill install
```

## Build, Test & Install

```sh
./bin/build    # compiles build/beam (~329 KB)
./bin/test     # runs offscreen Qt Test suite (incl. loopback LocalSend v2 file & URL transfers)
./bin/install  # builds and installs Arch package (binary + .desktop + SVG icon)
```

## License

MIT — see [LICENSE](LICENSE).
