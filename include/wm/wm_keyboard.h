#pragma once

#include <wayland-server.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>

struct wm_seat;

struct wm_keyboard {
    struct wl_list link;   // wm_seat::wm_keyboards
    struct wm_seat* wm_seat;

    struct wlr_input_device* wlr_input_device;
    struct wlr_keyboard* wlr_keyboard;

    struct wl_listener destroy;
    struct wl_listener key;
    struct wl_listener modifiers;

    /* Pressed, but kept from clients - i.e. part of a shortcut. They do not get to know about the release either */
    uint32_t captured[WLR_KEYBOARD_KEYS_CAP];
    size_t n_captured;
};

void wm_keyboard_init(struct wm_keyboard* keyboard, struct wm_seat* seat, struct wlr_input_device* input_device);
void wm_keyboard_destroy(struct wm_keyboard* keyboard);
void wm_keyboard_reconfigure(struct wm_keyboard* keyboard);

/* Keys which are pressed as far as clients are concerned, returns their number */
size_t wm_keyboard_get_client_keycodes(struct wm_keyboard* keyboard, uint32_t keycodes[WLR_KEYBOARD_KEYS_CAP]);
