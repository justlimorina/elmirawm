# Elmira (`elmirawm`)

**Elmira** (`elmirawm`) is a lightweight, **floating-first** Wayland compositor built cleanly on [`wlroots`](https://gitlab.freedesktop.org/wlroots/wlroots) (`0.20+`), featuring native **Material Design 3 (MD3)** Server-Side Decorations (SSD), HiDPI-aware vector rendering, desktop shell IPC, and hot-reloadable TOML configuration.

![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)
![Wayland](https://img.shields.io/badge/Protocol-Wayland-orange.svg)
![MD3](https://img.shields.io/badge/Design-Material_Design_3-purple.svg)

---

## Features

- **Floating-First Window Management**: Windows spawn floating and centered or cascaded on the usable work area (`never (0, 0)`), with an optional tiling fallback (`Super+Shift+Space`).
- **7-Zone Edge & Corner Snapping**: Drag windows to screen edges or corners for half-screen, quarter-screen, or maximized snap with translucent preview.
- **Native Material Design 3 SSD**:
  - HiDPI-scaled Cairo vector rounded outer borders (`border_radius`, `border_width`, `active_border`, `inactive_border`).
  - Elevation Level 3 (active) and Level 1 (inactive) ambient drop shadows.
- **Desktop Context Menu (MD3)**: Vector-rendered Cairo/Pango right-click desktop menu driven by `[[menu.item]]` in TOML.
- **Standard Wayland Shell & IME Protocols**:
  - `wlr-layer-shell-v1`, `wlr-foreign-toplevel-management-v1`, `wlr-output-management-v1`, `wlr-output-power-management-v1`, `xdg-decoration-v1`.
  - `text-input-v3`, `input-method-v2`, `virtual-keyboard-v1`, `virtual-pointer-v1` (ready for `fcitx5`).
- **XWayland Support**: Enabled via `-DXWAYLAND` for legacy X11/Chrome/Electron apps.
- **TOML Configuration (`~/.config/elmira/config.toml` or `~/.config/elmirawm/config.toml`)**: Hot-reloadable via `SIGHUP` or `Super+Shift+R`.

---

## Building & Dependencies

Debian Testing / Ubuntu prerequisites:

```bash
sudo apt update
sudo apt install -y build-essential pkg-config wayland-protocols libwayland-dev \
  libwlroots-0.20-dev libxkbcommon-dev libinput-dev libcairo2-dev libpango1.0-dev \
  libxcb1-dev libxcb-icccm4-dev
```

Compile and install:

```bash
make clean && make
sudo make install
```

---

## License

`elmirawm` is licensed under the [MIT License](LICENSE). Bundled third-party components (`toml.c`/`toml.h` by CK Tan and protocol XMLs under `protocols/`) remain under their respective permissive MIT licenses as noted inside each file.
