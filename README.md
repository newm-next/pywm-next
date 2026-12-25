# pywm-next - a fork of pywm

This is a fork of [pywm](https://github.com/jbuchermn/pywm).

pywm-next is an abstraction layer for [newm-next](https://github.com/newm-next/newm-next) encapsulating all c code.

Basically this is a very tiny compositor built on top of [wlroots](https://github.com/swaywm/wlroots), making all the assumptions that wlroots does not.
On the Python side pywm exposes Wayland clients (XDG and XWayland) as so-called views and passes along all input. 
This way, handling the positioning of views, animating their movement, ... based on keystrokes or touchpad inputs (i.e. the logical, not performance-critical part of any compositor) is possible Python-side,
 whereas rendering and all other performance-critical aspects are handled by C code.

Check the Python class `PyWM` and c struct `wm_server` for a start, as well as newms `Layout`. 

## BUT WHY PYTHON?????

when you use a custom configuration DSL, i.e sway/i3/hyprland, you can set values but not do anything creative to get said values.

With python, you can do lots of complex(or not so complex) and creative things to get values to set.


## Install

you should have no reason to install this, it is installed as a dependency of newm-next


### Build Dependenices

Prerequisites for PyWM, apart from Python, are given by [wlroots](https://gitlab.freedesktop.org/wlroots/wlroots/) (currently 0.20.3, included as a submodule):

* python and pip
* gcc, meson (>= 1.3) and ninja
* pkg-config
* wayland (>= 1.24)
* wayland-protocols (>= 1.47)
* xorg-xwayland
* EGL
* GLESv2
* libdrm (>= 2.4.129)
* hwdata and libdisplay-info (without these wlroots is built without the DRM backend, i.e. does not run from a TTY)
* GBM
* libinput
* xkbcommon (>= 1.8)
* udev
* pixman (>= 0.43)
* libseat


```
pip3 install git+https://github.com/newm-next/pywm-next
```

If meson fails with `No module named 'mesonbuild'` (meson installed by the distribution, e.g. on Arch), add `--no-build-isolation`; `setuptools` then has to be installed as well.

In case of issues, clone the repo and execute `git submodule update --init --recursive && meson setup build && ninja -C build` in order to debug.

## Wayland protocols

Besides the core protocol and `xdg-shell`:

| For                          | Protocols                                                                                         |
|------------------------------|---------------------------------------------------------------------------------------------------|
| Bars, launchers, ...         | `wlr-layer-shell`                                                                                 |
| Games, virtual machines      | `pointer-constraints`, `relative-pointer`                                                         |
| Cursor, touchpad             | `cursor-shape`, `pointer-gestures`                                                                |
| Focusing on behalf of the user | `xdg-activation` (event `request_activate` of the view, only with a token stemming from input; otherwise, as well as for XWayland, `request_attention`)  |
| Clipboard                    | `primary-selection`, `ext-data-control`, `wlr-data-control`                                       |
| Idle                         | `idle-inhibit`, `ext-idle-notify`                                                                 |
| Screenshots, recording       | `wlr-screencopy`, `wlr-export-dmabuf`                                                             |
| Rendering                    | `linux-dmabuf`, `viewporter`, `presentation-time`                                                 |
| Outputs                      | `xdg-output`, `wlr-gamma-control`                                                                 |
| Virtual input                | `virtual-keyboard`, `wlr-virtual-pointer`                                                         |
| Decorations                  | `xdg-decoration`, `kde-server-decoration`                                                         |

## Configuration

Configuration is handled via key-value pairs given to the `PyWM` contructor:

| Key                             | Default    | Description                                                                                             |
|---------------------------------|------------|---------------------------------------------------------------------------------------------------------|
| `enable_xwayland`               | `False`    | Boolean: Start `XWayland`                                                                               |
| `xkb_model`                     | 	       | String: Keyboard model (`xkb`)                                                                          |
| `xkb_layout`                    |            | String: Keyboard layout (`xkb`)                                                                         |
| `xkb_variant`                   |            | String: Keyboard variant (`xkb`)                                                                        |
| `xkb_options`                   |            | String: Keyboard options (`xkb`)                                                                        |
| `outputs`                       |            | List of dicts: Output configuration (see next lines)                                                    |
| `output.name`                   | `""`       | String: Name of output to attach config to actual output                                                |
| `output.scale`                  | `1.0`      | Number: HiDPI scale of output                                                                           |
| `output.width`                  | `0`        | Integer: Output width (or zero to use preferred)                                                        |
| `output.height`                 | `0`        | Integer: Output height (or zero to use preferred)                                                       |
| `output.mHz`                    | `0`        | Integer: Output refresh rate in milli Hertz (or zero to use preferred)                                  |
| `output.pos_x`                  | `None`     | Integer: Output position x in layout (or None to be placed automatically)                               |
| `output.pos_y`                  | `None`     | Integer: Output position y in layout (or None to be placed automatically)                               |
| `output.transform`              | `0`        | Integer: Rotation of the output as `wl_output.transform` (0 to 3: 0, 90, 180, 270 degrees counter-clockwise) |
| `output.enabled`                | `True`     | Boolean: Turn it off if False, as if it was not there. Ignored as long as there is no other output       |
| `xcursor_theme`                 |            | String: `XCursor` theme (if not set, read from; if set, exported to `XCURSOR_THEME`)                    |
| `xcursor_size`                  | `24`       | Integer: `XCursor` size  (if not set, read from; if set, exported to `XCURSOR_SIZE`)                    |
| `tap_to_click`                  | `True`     | Boolean: On tocuhpads use tap for click enter                                                           |
| `natural_scroll`                | `True`     | Boolean: On touchpads use natural scrolling enter                                                       |
| `focus_follows_mouse`           | `True`     | Boolean: `Focus` window upon mouse enter                                                                |
| `focus_on_enter_only`           | `False`    | Boolean: Do so only if the mouse gets to another window, not with every movement                        |
| `resize_blend_time`             | `0.15`     | Number: Seconds to blend from the old into the new contents of a window resized while animated (or 0)   |
| `contstrain_popups_to_toplevel` | `False`    | Boolean: Try to keep popups contrained within their window                                              |
| `encourage_csd`                 | `True`     | Boolean: Encourage clients to show client-side-decorations (see `wlr_server_decoration_manager`)        |
| `debug`                         | `False`    | Boolean: Loglevel debug plus output debug information to stdout on every F1 press                       |
| `texture_shaders`               | `basic`    | String: Shaders to use for texture rendering (see `src/wm/shaders/texture`)                             |
| `renderer_mode`                 | `pywm`     | String: Renderer mode, `pywm` (enable pywm renderer, and therefore blur), `wlr` (disable pywm renderer) |


### Troubleshooting

#### seatd

Be aware that current wlroots requires `seatd` under certain circumstances. Example systemd service (be sure to place your user in group `_seatd`):

```
[Unit]
Description=Seat management daemon
Documentation=man:seatd(1)

[Service]
Type=simple
ExecStart=seatd -g _seatd
Restart=always
RestartSec=1

[Install]
WantedBy=multi-user.target
```
