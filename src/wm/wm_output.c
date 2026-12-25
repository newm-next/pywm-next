#define _POSIX_C_SOURCE 200809L

#include "wm/wm_output.h"
#include "wm/wm_config.h"
#include "wm/wm_layout.h"
#include "wm/wm_renderer.h"
#include "wm/wm_server.h"
#include "wm/wm_util.h"
#include "wm/wm_view.h"
#include "wm/wm_widget.h"
#include "wm/wm_seat.h"
#include "wm/wm_cursor.h"
#include "wm/wm_composite.h"
#include <assert.h>
#include <time.h>
#include <stdlib.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <wlr/util/transform.h>
#include <wlr/render/swapchain.h>
#include <wlr/types/wlr_gamma_control_v1.h>

/* #define DEBUG_DAMAGE_HIGHLIGHT */
/* #define DEBUG_DAMAGE_RERENDER */

/*
 * Callbacks
 */
static void handle_destroy(struct wl_listener *listener, void *data) {
    wlr_log(WLR_DEBUG, "Output: Destroy");
    struct wm_output *output = wl_container_of(listener, output, destroy);
    wm_output_destroy(output);
}

static void handle_commit(struct wl_listener *listener, void *data) {
    struct wm_output *output = wl_container_of(listener, output, commit);
    struct wlr_output_event_commit *event = data;

    if(!output->disabled && event->state->committed & (WLR_OUTPUT_STATE_MODE | WLR_OUTPUT_STATE_SCALE | WLR_OUTPUT_STATE_TRANSFORM)){
        wm_output_damage_whole(output);
    }
}

static void handle_request_state(struct wl_listener *listener, void *data) {
    wlr_log(WLR_DEBUG, "Output: Request state");
    struct wm_output *output = wl_container_of(listener, output, request_state);
    struct wlr_output_event_request_state *event = data;

    /* E.g. resize of the window if running nested */
    wlr_output_commit_state(output->wlr_output, event->state);
}

static void handle_damage(struct wl_listener *listener, void *data) {
    struct wm_output *output = wl_container_of(listener, output, damage);
    const struct wlr_output_event_damage *event = data;

    /* Software cursors - contrary to its documentation, wlroots provides output coordinates here */
    wm_output_damage(output, event->damage);
}

static void handle_needs_frame(struct wl_listener *listener, void *data) {
    struct wm_output *output = wl_container_of(listener, output, needs_frame);
    wlr_output_schedule_frame(output->wlr_output);
}

static int handle_retry(void *data) {
    struct wm_output *output = data;
    if(output->wlr_output->enabled) wlr_output_schedule_frame(output->wlr_output);
    return 0;
}

static void handle_present(struct wl_listener *listener, void *data) {
    struct wm_output *output = wl_container_of(listener, output, present);
}


static void apply_gamma(struct wm_output *output, struct wlr_output_state *state) {
    if(!output->gamma_changed) return;
    output->gamma_changed = false;

    struct wlr_gamma_control_v1 *control = wlr_gamma_control_manager_v1_get_control(
            output->wm_server->wlr_gamma_control_manager, output->wlr_output);
    if(!wlr_gamma_control_v1_apply(control, state) || !wlr_output_test_state(output->wlr_output, state)){
        wlr_log(WLR_DEBUG, "Could not apply gamma table");
        state->committed &= ~WLR_OUTPUT_STATE_COLOR_TRANSFORM;
        wlr_gamma_control_v1_send_failed_and_destroy(control);
    }
}

static bool render(struct wm_output *output, struct timespec now) {
    struct wm_renderer *renderer = output->wm_server->wm_renderer;

    struct wlr_output_state state;
    wlr_output_state_init(&state);

    if(!wlr_output_configure_primary_swapchain(output->wlr_output, &state, &output->wlr_output->swapchain)){
        wlr_log(WLR_DEBUG, "Configuring swapchain failed");
        wlr_output_state_finish(&state);
        return false;
    }

    struct wlr_buffer *buffer = wlr_swapchain_acquire(output->wlr_output->swapchain);
    if(!buffer){
        wlr_log(WLR_DEBUG, "Acquiring buffer failed");
        wlr_output_state_finish(&state);
        return false;
    }

    /* Ensure z-indes */
    wm_server_update_contents(output->wm_server);

    /* Begin render */
    if(!wm_renderer_begin(renderer, output, buffer)){
        wlr_log(WLR_DEBUG, "Begin render failed");
        wlr_buffer_unlock(buffer);
        wlr_output_state_finish(&state);
        return false;
    }

    /* Damage of this frame (for the backend) */
    wlr_output_state_set_damage(&state, &output->wlr_damage_ring.current);

    /* Damage to be repainted, given the age of the buffer */
    pixman_region32_t damage;
    pixman_region32_init(&damage);
    wlr_damage_ring_rotate_buffer(&output->wlr_damage_ring, buffer, &damage);

#ifdef DEBUG_DAMAGE_RERENDER
    pixman_region32_union_rect(&damage, &damage, 0, 0, buffer->width, buffer->height);
#endif

    /* Everything from here on is in output coordinates */
    wlr_region_transform(&damage, &damage, output->wlr_output->transform, buffer->width, buffer->height);

#ifdef DEBUG_DAMAGE_HIGHLIGHT
    pixman_region32_t whole;
    pixman_region32_init_rect(&whole, 0, 0, INT16_MAX, INT16_MAX);
    wm_renderer_clear(renderer, &whole, (float[]){1, 1, 0, 1});
    pixman_region32_fini(&whole);
    pixman_region32_union_rect(&state.damage, &state.damage, 0, 0, buffer->width, buffer->height);
#endif

    /* 
     * This does not catch all cases, where clearing is necessary - specifically, if only the texture contains transparency,
     * but compositor opacaity is set to 1, needs_clear will be false.
     *
     * In the end the assumption is there's always a background and this catches a fading out background */
    bool needs_clear = false;
    struct wm_content *r;
    wl_list_for_each_reverse(r, &output->wm_server->wm_contents, link) {
        if(wm_content_get_opacity(r) < 1. - 0.0001){
            needs_clear=true;
            break;
        }
    }

    struct wm_compose_chain* chain = wm_compose_chain_from_damage(output->wm_server, output, &damage);

    struct wm_compose_chain* last = chain;
    while(last->lower) last = last->lower;

    if(needs_clear){
        wm_renderer_to_buffer(renderer, 0);
        wm_renderer_clear(renderer, &damage, (float[]){ 0., 0., 0., 1.});

        if(last != chain){
            wm_renderer_to_buffer(renderer, 1);
            wm_renderer_clear(renderer, &last->damage, (float[]){ 0., 0., 0., 1.});
        }
    }

    if(last != chain){
        wm_renderer_to_buffer(renderer, 1);
    }

    /* Do render */
    for(struct wm_compose_chain* at=last; at; at=at->higher){
        wl_list_for_each_reverse(r, &output->wm_server->wm_contents, link) {
            if(at->lower && wm_content_get_z_index(r) < at->lower->z_index) continue;
            if(wm_content_get_z_index(r) > at->z_index) break;

            if(wm_content_get_opacity(r) < 0.0001) continue;
            wm_content_render(r, output, &at->damage, now);
        }
        if(at->composite){
            wm_composite_apply(at->composite, output, &at->composite_output, now);
        }
    }

    if(last != chain){
        wm_renderer_to_buffer(renderer, 1);
    }

    /* End render */
    bool success = wm_renderer_end(renderer, &chain->damage, output);
    wm_compose_chain_free(chain);
    pixman_region32_fini(&damage);

    /* Commit */
    if(success){
        wlr_output_state_set_buffer(&state, buffer);
        apply_gamma(output, &state);
        success = wlr_output_commit_state(output->wlr_output, &state);
    }

    wlr_buffer_unlock(buffer);
    wlr_output_state_finish(&state);

    return success;
}

static void handle_frame(struct wl_listener *listener, void *data) {
    struct wm_output *output = wl_container_of(listener, output, frame);
    if(output->disabled) return;

    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    double diff = msec_diff(now, output->last_frame);
    if(output->expecting_frame &&  output->wlr_output->current_mode && diff > 1.5 * 1000000./output->wlr_output->current_mode->refresh){
        wlr_log(WLR_DEBUG, "Output %d dropped frame (%.2fms)", output->key, diff);
    }

    bool needs_frame = output->wlr_output->needs_frame ||
        pixman_region32_not_empty(&output->wlr_damage_ring.current);
#ifdef DEBUG_DAMAGE_RERENDER
    needs_frame = true;
#endif

    if (needs_frame) {
        DEBUG_PERFORMANCE(render, output->key);
        TIMER_START(render);
        if(!render(output, now)){
            wlr_log(WLR_DEBUG, "Commit frame failed");

            /* Possibly only temporary (e.g. EBUSY from DRM) - repaint everything shortly */
            wlr_damage_ring_add_box(&output->wlr_damage_ring, &(struct wlr_box){
                .width = output->wlr_output->width, .height = output->wlr_output->height });
            wl_event_source_timer_update(output->retry_timer, 16);
        }
        TIMER_STOP(render);
        TIMER_PRINT(render);

        /*
         * Synchronous update is best scheduled immediately after frame
         */
        DEBUG_PERFORMANCE(present_frame, output->key);
        wm_server_schedule_update(output->wm_server, output);

        output->expecting_frame = true;
    } else {
        DEBUG_PERFORMANCE(skip_frame, output->key);
        output->expecting_frame = false;
    }

    output->last_frame = now;
}

/*
 * Class implementation
 */

static const char* wm_output_overridden_name = NULL;
void wm_output_override_name(const char* name){
    wm_output_overridden_name = name;
}

static double configure(struct wm_output* output){
    if(output->disabled){
        struct wlr_output_state off;
        wlr_output_state_init(&off);
        wlr_output_state_set_enabled(&off, false);
        wlr_log(WLR_INFO, "Output: Turning off %s", output->wlr_output->name);
        if(output->wlr_output->enabled && !wlr_output_commit_state(output->wlr_output, &off)){
            wlr_log(WLR_INFO, "Output: Could not commit");
        }
        wlr_output_state_finish(&off);
        return 1.;
    }

    struct wm_config_output* config = wm_config_find_output(output->wm_layout->wm_server->wm_config, output->wlr_output->name);
    double dpi = 0.;

    struct wlr_output_state state;
    wlr_output_state_init(&state);

    /* Set mode */
    if (!wl_list_empty(&output->wlr_output->modes)) {
        struct wlr_output_mode *pref =
            wlr_output_preferred_mode(output->wlr_output);
        struct wlr_output_mode *best = NULL;

        struct wlr_output_mode *mode;
        wl_list_for_each(mode, &output->wlr_output->modes, link) {
            wlr_log(WLR_INFO, "Output: Output supports %dx%d(%d) %s",
                    mode->width, mode->height, mode->refresh,
                    mode->preferred ? "(Preferred)" : "");

            if (config) {
                // Sway logic
                if (mode->width == config->width &&
                    mode->height == config->height) {
                    if (mode->refresh == config->mHz) {
                        best = mode;
                        break;
                    }
                    if (best == NULL || mode->refresh > best->refresh) {
                        best = mode;
                    }
                }
            }
        }

        if (!best)
            best = pref;

        dpi = output->wlr_output->phys_width > 0 ? (double)best->width * 25.4 / output->wlr_output->phys_width : 0;
        wlr_log(WLR_INFO, "Output: Setting mode: %dx%d(%d)", best->width, best->height, best->refresh);
        wlr_output_state_set_mode(&state, best);
    }else{
        int w = config ? config->width : 0;
        int h = config ? config->height : 0;
        int mHz = config ? config->mHz : 0;
        if(w <= 0){
            wlr_log(WLR_INFO, "Output: Need to configure width for custom mode - defaulting to 1920");
            w = 1920;
        }
        if(h <= 0){
            wlr_log(WLR_INFO, "Output: Need to configure height for custom mode - defaulting to 1280");
            h = 1280;
        }
        dpi = output->wlr_output->phys_width > 0 ? (double)w * 25.4 / output->wlr_output->phys_width : 0;
        wlr_log(WLR_INFO, "Output: Setting custom mode - %dx%d(%d)", w, h, mHz);
        wlr_output_state_set_custom_mode(&state, w, h, mHz);
    }


    enum wl_output_transform transform = config ? config->transform : WL_OUTPUT_TRANSFORM_NORMAL;
    wlr_output_state_set_transform(&state, transform);

    wlr_output_state_set_enabled(&state, true);

    /* Set HiDPI scale */
    double scale = config ? config->scale : -1.0;
    if(scale < 0.1){
        if(dpi > 182){
            wlr_log(WLR_INFO, "Output: Assuming HiDPI scale");
            scale = 2.;
        }else{
            scale = 1.;
        }
    }

    wlr_log(WLR_INFO, "Output: Setting scale to %f", scale);
    wlr_output_state_set_scale(&state, scale);

    if (!wlr_output_commit_state(output->wlr_output, &state)) {
        wlr_log(WLR_INFO, "Output: Could not commit");
    }
    wlr_output_state_finish(&state);

    return scale;
}

bool wm_output_init(struct wm_output *output, struct wm_server *server,
        struct wm_layout *layout, struct wlr_output *out) {
    if(wm_output_overridden_name){
        wlr_output_set_name(out, wm_output_overridden_name);
        wm_output_overridden_name = NULL;
    }
    wlr_log(WLR_INFO, "New output: %s: %s (%s) - use name: '%s' to configure", out->make, out->model, out->description, out->name);
    output->wm_server = server;
    output->wm_layout = layout;
    output->wlr_output = out;

    if (!wm_renderer_init_output(server->wm_renderer, output)) {
        wlr_log(WLR_ERROR, "Failed to init output render");
        return false;
    }

    wlr_damage_ring_init(&output->wlr_damage_ring);
    output->retry_timer = wl_event_loop_add_timer(server->wl_event_loop, handle_retry, output);

    double scale = configure(output);

    output->destroy.notify = handle_destroy;
    wl_signal_add(&output->wlr_output->events.destroy, &output->destroy);

    output->commit.notify = handle_commit;
    wl_signal_add(&output->wlr_output->events.commit, &output->commit);

    output->present.notify = handle_present;
    wl_signal_add(&output->wlr_output->events.present, &output->present);

    output->frame.notify = handle_frame;
    wl_signal_add(&output->wlr_output->events.frame, &output->frame);

    output->damage.notify = handle_damage;
    wl_signal_add(&output->wlr_output->events.damage, &output->damage);

    output->needs_frame.notify = handle_needs_frame;
    wl_signal_add(&output->wlr_output->events.needs_frame, &output->needs_frame);

    output->request_state.notify = handle_request_state;
    wl_signal_add(&output->wlr_output->events.request_state, &output->request_state);

    /* Let the cursor know we possibly have a new scale */
    wm_cursor_ensure_loaded_for_scale(server->wm_seat->wm_cursor, scale);

#ifdef WM_CUSTOM_RENDERER
    output->renderer_buffers = NULL;
#endif

    output->gamma_changed = false;
    output->expecting_frame = false;
    clock_gettime(CLOCK_MONOTONIC, &output->last_frame);

    return true;
}

void wm_output_damage(struct wm_output* output, const pixman_region32_t* region){
    int width, height;
    wlr_output_transformed_resolution(output->wlr_output, &width, &height);

    pixman_region32_t damage;
    pixman_region32_init(&damage);
    pixman_region32_intersect_rect(&damage, region, 0, 0, width, height);
    wlr_region_transform(&damage, &damage,
            wlr_output_transform_invert(output->wlr_output->transform), width, height);
    wlr_damage_ring_add(&output->wlr_damage_ring, &damage);
    pixman_region32_fini(&damage);

    wlr_output_schedule_frame(output->wlr_output);
}

void wm_output_damage_whole(struct wm_output* output){
    wlr_damage_ring_add_box(&output->wlr_damage_ring, &(struct wlr_box){
        .width = output->wlr_output->width, .height = output->wlr_output->height });
    wlr_output_schedule_frame(output->wlr_output);
}

void wm_output_reconfigure(struct wm_output* output){
    double scale = configure(output);
    wm_cursor_ensure_loaded_for_scale(output->wm_layout->wm_server->wm_seat->wm_cursor, scale);
}

void wm_output_destroy(struct wm_output *output) {
    wl_list_remove(&output->destroy.link);
    wl_list_remove(&output->commit.link);
    wl_list_remove(&output->present.link);
    wl_list_remove(&output->frame.link);
    wl_list_remove(&output->damage.link);
    wl_list_remove(&output->needs_frame.link);
    wl_list_remove(&output->request_state.link);
    wl_event_source_remove(output->retry_timer);
    wl_list_remove(&output->link);
    wm_layout_remove_output(output->wm_layout, output);
    wlr_damage_ring_finish(&output->wlr_damage_ring);

#if WM_CUSTOM_RENDERER
    wm_renderer_buffers_destroy(output->renderer_buffers);
#endif
}
