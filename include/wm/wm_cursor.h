#pragma once

#include <wayland-server.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_pointer_gestures_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>

struct wm_cursor;
struct wm_seat;
struct wm_layout;
struct wm_output;
struct wm_pointer;

/* wlroots falls back to left_ptr if the theme does not provide it */
#define WM_CURSOR_DEFAULT_IMAGE "default"

struct wm_cursor {
    struct wm_seat* wm_seat;

    struct wlr_cursor* wlr_cursor;
    struct wlr_xcursor_manager* wlr_xcursor_manager;

    struct wl_listener motion;
    struct wl_listener motion_absolute;
    struct wl_listener button;
    struct wl_listener axis;
    struct wl_listener frame;
    struct wl_listener surface_destroy;

	struct wlr_pointer_gestures_v1 *pointer_gestures;
	struct wl_listener pinch_begin;
	struct wl_listener pinch_update;
	struct wl_listener pinch_end;
	struct wl_listener swipe_begin;
	struct wl_listener swipe_update;
	struct wl_listener swipe_end;

    bool swipe_started;
    bool pinch_started;


    struct wlr_relative_pointer_manager_v1* relative_pointer_manager;
    struct wlr_pointer_constraints_v1* pointer_constraints;
    struct wl_listener new_constraint;

    /* Currently active one, possibly NULL */
    struct wlr_pointer_constraint_v1* constraint;
    struct wl_listener constraint_destroy;

    uint32_t msec_delta;

    /* Set from python - final say about whether a cursor is displayed */
    int cursor_visible;

    /* Displayed unless client_image is set, NULL to hide the cursor */
    const char* image;

    struct {
        struct wlr_surface* surface;
        int32_t hotspot_x;
        int32_t hotspot_y;
    } client_image;
};

void wm_cursor_init(struct wm_cursor* cursor, struct wm_seat* seat, struct wm_layout* layout);
void wm_cursor_ensure_loaded_for_scale(struct wm_cursor* cursor, double scale);

void wm_cursor_set_visible(struct wm_cursor* cursor, int visible);
/* image has to be a constant, or NULL to hide the cursor */
void wm_cursor_set_image(struct wm_cursor* cursor, const char* image);
void wm_cursor_set_image_surface(struct wm_cursor* cursor, struct wlr_surface* surface, int32_t hotspot_x, int32_t hotspot_y);
void wm_cursor_set_position(struct wm_cursor* cursor, int pos_x, int pos_y);

void wm_cursor_destroy(struct wm_cursor* cursor);
void wm_cursor_add_pointer(struct wm_cursor* cursor, struct wm_pointer* pointer);
void wm_cursor_update(struct wm_cursor* cursor);

/*
 * Pointer constraints (e.g. games) are active as long as their view has got both pointer and keyboard focus
 */
void wm_cursor_update_constraint(struct wm_cursor* cursor);

void wm_cursor_reconfigure(struct wm_cursor* cursor);


