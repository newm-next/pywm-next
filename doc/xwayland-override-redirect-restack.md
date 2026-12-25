# XWayland override-redirect restack crash

## Status

- **Branch:** `fix/xwayland-override-redirect-restack`
- **pywm-next baseline:** `d95cb4fc50ec905687952ef5986d84ae8955123d`
- **wlroots submodule:** `4748d7d6088bf598e8f0858f128b9d2c99f3f6e0` (`0.20.3`)
- **newm-next used for reproduction:** `f8eccbf1f49ee0083af768668222f3922f1ed62e`
- **Patch status:** built, and tested with headless compositors (newm-next and
  fluorite-next) and a synthetic X11 client. Not tested yet with Dunst itself,
  nor in a session on real hardware

The restack assertion described below is one of three crashes. Fixing it alone
is not enough, see [Two more crashes](#two-more-crashes).

## Summary

newm-next can abort when an X11 client creates an `override_redirect`
surface and that surface is activated. The immediate failure is an assertion
in wlroots:

```text
python: xwayland/xwm.c:1373: void wlr_xwayland_surface_restack(
    struct wlr_xwayland_surface *, struct wlr_xwayland_surface *,
    enum xcb_stack_mode_t): Assertion `!xsurface->override_redirect' failed.
```

Dunst 1.13.2 was the client mapped immediately before the failure. The crash
happened while Ghostty 1.3.1 was being launched with `Super+Return`, but the
log does **not** show that Ghostty itself caused the assertion. The log also
does not include the window ID of the surface passed to `restack()`, so Dunst
is a plausible trigger, but identifying it as the asserting surface is an
inference rather than a directly logged fact. Ghostty subsequently reported a
broken Wayland pipe after the compositor exited.

The minimal patch in this branch prevents pywm from calling
`wlr_xwayland_surface_restack()` for an `override_redirect` surface. Normal
managed XWayland surfaces keep the existing restack behavior.

## Environment and evidence

The reproduction was on Gentoo with OpenRC/elogind, an AMD GPU, newm-next
with `pywm.enable_xwayland = True`, and `LIBSEAT_BACKEND=logind`.

Relevant excerpts from `~/.cache/newm/newm_log` (PIDs omitted here):

```text
[INFO] [libseat] Seat opened with backend 'logind'
[INFO] [xwayland/server.c:108] Starting Xwayland on :0
[DEBUG] [../src/wm/wm_view_xwayland.c:222] New wm_view (xwayland): Dunst, Dunst, Dunst
[INFO] view.py:833: Init: <View ...: Dunst, Dunst, Dunst, ..., xwayland=True, floating=False, focused=False, panel=None, ...>
[INFO] view.py:887: Show: <View ...: Dunst, Dunst, Dunst, ..., xwayland=True, floating=False, focused=False, panel=None, ...>
[DEBUG] view.py:751: Show - tiled: <View ...: Dunst, Dunst, Dunst, ...>
[DEBUG] [../src/wm/wm_seat.c:239] Updating focus
python: xwayland/xwm.c:1373: ... Assertion `!xsurface->override_redirect' failed.
```

Ghostty's later messages included:

```text
[glfw error 65544]: Wayland: fatal display error: Broken pipe
warning(gtk_ghostty_application): error initializing windowing protocol
warning(gtk_ghostty_application): error registering application: The connection is closed
```

These messages are consistent with the Wayland connection disappearing after
the compositor abort; they are not the primary error.

## Root cause

### 1. pywm creates a view for every new XWayland surface

`src/wm/wm_server.c`, in `handle_new_xwayland_surface()`, currently does the
following for every surface announced by wlroots:

```c
struct wm_view_xwayland* view = calloc(1, sizeof(struct wm_view_xwayland));
wm_view_xwayland_init(view, server, surface);
```

There is no `surface->override_redirect` check at this point.

### 2. newm can treat the surface as a regular tiled view

In the captured log, Dunst is initialized with `floating=False` and
`panel=None`, then shown as `Show - tiled`. This shows how newm handled that
client, but the log does not prove that Dunst was the surface which reached
`restack()`. It does show that newm had no rule rejecting or specially
classifying Dunst before the focus operation.

This document does not claim that tiling Dunst is the only bug. It is the
state observed immediately before the assertion, and it may be a separate
issue in the handling of override-redirect clients.

### 3. Activation unconditionally restacks the XWayland surface

The baseline contains both of these activation routes:

```text
wm_view_xwayland_focus()
  -> wm_seat_focus_surface()
       -> wm_view_set_activated(view, true)
            -> wm_view_xwayland_set_activated()
                 -> wlr_xwayland_surface_activate(...)
                 -> wlr_xwayland_surface_restack(..., XCB_STACK_MODE_ABOVE)
  -> wm_view_xwayland_set_activated(super, true)  /* second activation */
       -> wlr_xwayland_surface_activate(...)
       -> wlr_xwayland_surface_restack(..., XCB_STACK_MODE_ABOVE)
```

The logged `Updating focus` message comes from the seat route. In the
baseline, both routes reach a restack call guarded only by `activated`; neither
checks `view->wlr_xwayland_surface->override_redirect`.

### 4. wlroots explicitly forbids that call for override-redirect surfaces

In the pinned wlroots submodule, `xwayland/xwm.c` defines
`wlr_xwayland_surface_restack()` with:

```c
assert(!xsurface->override_redirect);
```

The adjacent comment explains that X11 clients expect override-redirect
windows to stay on top and that the compositor should avoid interfering with
their stacking. The pywm call therefore violates the wlroots API contract and
causes an intentional assertion failure rather than a recoverable error.

## What is proven and what is not

**Proven by the log and source:**

- XWayland was enabled.
- A Dunst XWayland view was created and shown as tiled.
- A focus update immediately preceded the assertion.
- The assertion is in `wlr_xwayland_surface_restack()` and proves that its
  target had `override_redirect` set; the log does not identify that target's
  window ID.
- In the baseline, the only pywm call to that function was the unconditional
  activation path in `wm_view_xwayland_set_activated()`.

**Not established by the available evidence:**

- Whether Dunst itself was the surface passed to `restack()`.
- Why Dunst was activated at that particular moment. D-Bus activation or a
  notification during startup is plausible, but was not proven.
- Whether Ghostty contributed indirectly by generating a notification.
- Whether all override-redirect clients crash, or only particular mapping and
  focus sequences.
- Whether skipping this restack fixes every stacking problem associated with
  override-redirect clients.

`Super+Return` should therefore be treated as the observed trigger for the
test, not as evidence of a defective Ghostty key binding.

## Patch

The branch changes `wm_view_xwayland_set_activated()` from:

```c
if(activated)
    wlr_xwayland_surface_restack(view->wlr_xwayland_surface, NULL, XCB_STACK_MODE_ABOVE);
```

to:

```c
if(activated && !view->wlr_xwayland_surface->override_redirect)
    wlr_xwayland_surface_restack(view->wlr_xwayland_surface, NULL, XCB_STACK_MODE_ABOVE);
```

`wlr_xwayland_surface_activate()` is still called. In the pinned wlroots,
`xwm_surface_activate()` returns early when passed an override-redirect
surface, so this does not add a new activation operation for that case. The
patch only avoids the stack operation that wlroots explicitly rejects for this
surface type.

This does not establish a correct focus policy for override-redirect clients.
Through the seat route, `wm_view_set_activated()` still sets `view->focused`,
and `wm_seat_focus_surface()` can still send a Wayland keyboard enter event.
Those behaviors need separate review and runtime testing.

### Scope and limitations

This is a **minimal defensive crash fix**, not a complete implementation of
override-redirect window management.

In particular, it does not change how newm classifies or tiles these views,
and it does not guarantee correct stacking or visibility for Dunst, dmenu, or
other override-redirect clients. Those behaviors need separate runtime tests
and may require a dedicated layer/unmanaged-surface policy.

## Alternatives considered

- **Ignore every override-redirect surface in
  `handle_new_xwayland_surface()`:** avoids managing them, but can make
  notifications, dmenu, and similar clients invisible. It is a broader
  behavior change than the crash fix proposed here.
- **Disable XWayland:** avoids X11 override-redirect surfaces but disables
  Firefox, dmenu, and other X11 applications. This is a workaround, not a fix.
- **Disable Dunst:** may avoid this particular trigger but leaves the pywm
  API violation in place and does not help other override-redirect clients.
- **Change the Ghostty binding:** not justified by the log; the failing call
  is in XWayland focus handling.

## Two more crashes

### Menus and tooltips: listeners added twice

An override-redirect window with a parent (same PID, or transient for it) is
turned into a `wm_view_xwayland_child`. While associating a surface, wlroots
sets `xsurface->surface`, reads the properties, which emits `set_parent`, and
emits `associate` only then:

```text
xwayland_surface_associate()
  -> set_parent -> try_to_find_parent() -> wm_view_xwayland_child_init()
       -> child_handle_associate()      /* the surface is there already */
  -> associate -> child_handle_associate()             /* once again */
```

Adding a `wl_listener` twice corrupts the lists of the surface. The compositor
crashes later on, in `wlr_surface_unmap()` or with the assertion
`wl_list_empty(&surface->events.commit.listener_list)`. Now `associate` is
ignored if it has been handled already.

### Timers changed by other threads

Not related to XWayland. `damage()` of the Python module is called by threads,
and used to call `wl_event_source_timer_update()` right there. libwayland is
not thread-safe, doing so while the event loop dispatches corrupts its timers.
Requests are passed to the event loop by means of an `eventfd` now.

### Results

| Scenario | Before | After |
| --- | --- | --- |
| Override-redirect window without a parent gets activated | assertion | fine |
| Managed window becomes override-redirect | assertion | fine |
| Parent of a menu is destroyed, the menu is unmapped | SIGSEGV | fine |
| Random X11 requests (fluorite-next, newm-next) | assertion | fine |
| Threads calling `damage()` all the time | abort in libwayland | fine |

As a precaution, windows declared transient for themselves or for each other do
not end up as their own ancestors anymore.

## Validation plan

What is left to be done is a test in a real session.
Use an isolated venv or build directory and keep the previous pywm binary so
that the change can be reverted without reinstalling system packages.

1. Build the branch with its submodules initialized, following the repository
   README (`git submodule update --init --recursive`, then the normal Meson or
   pip build). Do not use an unpinned `newm-update` for this test.
2. Start newm-next from a free TTY with `LIBSEAT_BACKEND=logind` and
   `pywm.enable_xwayland = True`.
3. Launch Ghostty with `Super+Return` while Dunst is available. Confirm that
   the compositor stays alive and that the terminal can be used.
4. Trigger a notification, for example with `dunstify`, and inspect
   `~/.cache/newm/newm_log`. Confirm that the previous assertion is gone.
5. Activate an ordinary managed XWayland application and verify that normal
   focus and restack behavior still works.
6. Test representative override-redirect clients such as Dunst and dmenu.
   Record visibility, focus, and stacking behavior separately; the patch does
   not claim to fix all of them.
7. Compare the new log with the captured failing sequence, especially
   `New wm_view (xwayland)`, `Show - tiled`, `Updating focus`, and any
   assertion or broken-pipe messages.

## Rollback

Switch back to the baseline branch or revert the source commit, then rebuild
the isolated pywm venv from the baseline. No Portage package or system
configuration needs to be changed for this source-level rollback.

## Upstream report checklist

An upstream report should include:

- the pywm-next and wlroots commits listed above;
- the newm-next commit and the fact that XWayland was enabled;
- the sanitized log excerpt in this document;
- the exact assertion and the pywm call path;
- the minimal patch and its limited scope;
- the results above, and those of the validation plan once performed.
