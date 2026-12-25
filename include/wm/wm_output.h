#ifndef WM_OUTPUT_H
#define WM_OUTPUT_H

#include <wayland-server.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_damage_ring.h>

struct wm_layout;
struct wm_renderer_buffers;

struct wm_output {
    struct wm_server* wm_server;
    struct wm_layout* wm_layout;
    struct wl_list link; // wm_layout::wm_outputs

    int layout_x; // Duplicated from wlr_output_layout
    int layout_y; // Duplicated from wlr_output_layout

    int key; // Unique key in a layout - update on layout change, -1 before the first one

    /* As of the last layout change (as well as layout_x, layout_y) */
    int layout_width;
    int layout_height;
    float layout_scale;

    char* paused_name; // See wm_layout::wm_outputs_paused
    bool disabled; // See wm_layout::wm_outputs_disabled

    struct wlr_output* wlr_output;
    struct wlr_damage_ring wlr_damage_ring; // In buffer-local coordinates

    struct wl_listener destroy;
    struct wl_listener commit;
    struct wl_listener present;
    struct wl_listener frame;
    struct wl_listener damage;
    struct wl_listener needs_frame;
    struct wl_listener request_state;

    /* Gamma table needs to be applied with next frame */
    bool gamma_changed;

    /* Schedules another frame after a failed one */
    struct wl_event_source* retry_timer;

    bool expecting_frame;
    struct timespec last_frame;

#if WM_CUSTOM_RENDERER
    struct wm_renderer_buffers* renderer_buffers;
#endif
};

/* Expects output to be zeroed, or the instance of a paused output (see wm_layout) */
bool wm_output_init(struct wm_output* output, struct wm_server* server, struct wm_layout* layout, struct wlr_output* out);
void wm_output_destroy(struct wm_output* output);

void wm_output_reconfigure(struct wm_output* output);

/* Add damage and schedule a frame - region is in (transformed) output coordinates */
void wm_output_damage(struct wm_output* output, const pixman_region32_t* region);
void wm_output_damage_whole(struct wm_output* output);


/*
 * Override name of next output to be initialised
 * Necessary, as wlroots provides no way of naming
 * headless outputs
 */
void wm_output_override_name(const char* name);


#endif
