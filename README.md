# waywallen-display

<a href="README.CN.md">中文 README</a> · <a href="README.RU.md">Русский README</a>

Desktop integration for the `waywallen` wallpaper daemon — lets KDE Plasma,
GNOME Shell, and other Linux desktop shells display `waywallen` wallpaper
output as a regular surface, with zero-copy GPU sharing via DMA-BUF.

## What's implemented

- **Protocol client** — C library that speaks `waywallen-display` v1 to the
  daemon and receives DMA-BUF frames plus acquire/release sync fences.
- **Qt 6 QML plugin** (`Waywallen.Display`) — drop-in `WaywallenSurface` item
  for Qt Quick scenes.
- **gobject plugin** — Helper for building `GdkTexture` through `waywallen-display`.
- **KDE Plasma wallpaper extension** — Plasma 6 kpackage built on the QML
  plugin.
- **GNOME Shell extension** — Shell 48–51 extension built on gobject plugin.
- **Wayland layer-shell client** — standalone
  wallpaper client for compositors that expose `zwlr_layer_shell_v1`.

## Wallpaper colors

Choose **Wallpaper colors** below a wallpaper’s layout controls in Waywallen.
The Qt Quick plugin, GTK presentation widget, and Wayland and X11 clients
apply tint, hue, saturation, brightness and contrast without modifying the
source buffers. The standalone clients apply edits to paused videos when
the next frame arrives.

Custom clients can register `waywallen_display_set_color_transform_callback`
before connecting. Apply the three rows to premultiplied RGBA, clamp each
result to the input alpha and preserve alpha. A null matrix restores the
original colors. Keep the outgoing frame’s colors during transitions and
save updates received between bindings for the next wallpaper. Clients that
omit the callback continue receiving the existing v9 events.

## Install

Prebuilt artifacts are published on the
[GitHub releases page](https://github.com/waywallen/waywallen-display/releases).

### KDE Plasma extension

Download `waywallen-kde-<version>-<arch>-embed.zip` from the latest release, then:

```sh
kpackagetool6 --type Plasma/Wallpaper -i waywallen-kde-<version>-<arch>-embed.zip
# -u to upgrade, -r to remove
```

> [!TIP]
> On KDE Plasma, restart the shell so the freshly installed QML plugin is picked up:
>
> ```sh
> systemctl --user restart plasma-plasmashell.service
> ```

> [!TIP]
> On X11(like steamdeck), plasmashell needs the EGL XCB backend.  
> Add a systemd user drop-in at:  
> `~/.config/systemd/user/plasma-plasmashell.service.d/override.conf`:
> 
> ```ini
> [Service]
> Environment=QT_XCB_GL_INTEGRATION=xcb_egl
> ```
> 
> Then reload and restart:
> 
> ```sh
> systemctl --user daemon-reload
> systemctl --user restart plasma-plasmashell.service
> ```

> [!TIP]
> For Nvidia user, better to use vulkan instead of egl due to the unstable driver issue.
> Add a systemd user drop-in at:  
> `~/.config/systemd/user/plasma-plasmashell.service.d/override.conf`:
> 
> ```ini
> [Service]
> Environment=QSG_RHI_BACKEND=vulkan
> ```
> 
> Then reload and restart:
> 
> ```sh
> systemctl --user daemon-reload
> systemctl --user restart plasma-plasmashell.service
> ```

### GNOME Shell extension

GNOME Shell 48–51 on Wayland (tested on Shell 50 and 51). Download `waywallen-gnome-<version>-<arch>.zip` from the
latest release, then:

```sh
gnome-extensions install --force waywallen-gnome-<version>-<arch>.zip
gnome-extensions enable org.waywallen.gnome@waywallen.io
```

Log back out and in to load it.

### Wayland layer-shell client

For Wayland compositors that expose `zwlr_layer_shell_v1` (for example
Hyprland, Sway, Niri), download
`waywallen-layer-shell-<version>-<arch>.tar.gz` from the latest release, then:

```sh
tar -xzf waywallen-layer-shell-<version>-<arch>.tar.gz
install -Dm755 waywallen-layer-shell-<version>-<arch>/waywallen-layer-shell ~/.local/bin/waywallen-layer-shell
cp -r waywallen-layer-shell-<version>-<arch>/share ~/.local/
```

The `share` directory contains the translation catalogs. Keep it when moving
the binary if localized CLI output is required.

```sh
waywallen-layer-shell
# optional:
waywallen-layer-shell --socket "$XDG_RUNTIME_DIR/waywallen/display.sock"
```

> [!NOTE]  
> The appimage version of waywallen has already embed waywallen-layer-shell.  
> And waywallen will manage it.

## Extensions

| Extension | Notes |
|------------|----------|
| [kde](./extensions/kde) | Plasma 6 wallpaper plugin |
| [gnome](./extensions/gnome) | GNOME Shell 48–51 extension (Wayland) |
| layer-shell | Client for wayland `zwlr_layer_shell_v1` |

## Building from source

See [BUILD.md](./BUILD.md).
