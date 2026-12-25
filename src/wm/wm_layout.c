#define _POSIX_C_SOURCE 200809L

#include <stdlib.h>
#include <assert.h>
#include <string.h>
#include <wlr/backend/session.h>
#include <wlr/util/log.h>
#include "wm/wm_layout.h"
#include "wm/wm_output.h"
#include "wm/wm.h"
#include "wm/wm_view.h"
#include "wm/wm_server.h"
#include "wm/wm_config.h"
#include "wm/wm_util.h"
#include "wm/wm_composite.h"
#include "wm/wm_seat.h"
#include "wm/wm_cursor.h"

/*
 * Callbacks
 */

static int _wm_output_key = 0;

static void update_paused(struct wm_layout* layout){
    struct wlr_session* session = layout->wm_server->wlr_session;
    if(layout->paused || !session || session->active) return;

    layout->paused = true;
    if(layout->wm_server->wm_seat){
        layout->paused_cursor_x = layout->wm_server->wm_seat->wm_cursor->wlr_cursor->x;
        layout->paused_cursor_y = layout->wm_server->wm_seat->wm_cursor->wlr_cursor->y;
    }
}

static void handle_change(struct wl_listener* listener, void* data){
    struct wm_layout* layout = wl_container_of(listener, layout, change);
    update_paused(layout);

    struct wm_output* output;
    int fastest_mHz = -1;
    wl_list_for_each(output, &layout->wm_outputs, link){
        if(!layout->paused) output->key = _wm_output_key++;

        if(output->wlr_output->refresh > fastest_mHz){
            layout->refresh_master_output = output->key;
            fastest_mHz = output->wlr_output->refresh;
            wlr_log(WLR_DEBUG, "Following master output: %d", layout->refresh_master_output);
        }

        if(layout->paused) continue;

        struct wlr_output_layout_output* o = wlr_output_layout_get(layout->wlr_output_layout, output->wlr_output);
        if(!o){
            wlr_log(WLR_ERROR, "Output not in output layout: %s", output->wlr_output->name);
        }else{
            output->layout_x = o->x;
            output->layout_y = o->y;
        }
        wlr_output_transformed_resolution(output->wlr_output, &output->layout_width, &output->layout_height);
        output->layout_scale = output->wlr_output->scale;
    }

    if(layout->paused) return;

    wm_callback_layout_change(layout);
    wm_layout_damage_whole(layout);
}

/*
 * Class implementation
 */
void wm_layout_init(struct wm_layout* layout, struct wm_server* server){
    layout->wm_server = server;
    wl_list_init(&layout->wm_outputs);
    layout->paused = false;
    wl_list_init(&layout->wm_outputs_paused);
    wl_list_init(&layout->wm_outputs_disabled);
    layout->update_disabled = NULL;

    layout->wlr_output_layout = wlr_output_layout_create(server->wl_display);
    assert(layout->wlr_output_layout);

    layout->change.notify = &handle_change;
    wl_signal_add(&layout->wlr_output_layout->events.change, &layout->change);
}

void wm_layout_destroy(struct wm_layout* layout) {
    if(layout->update_disabled) wl_event_source_remove(layout->update_disabled);
    wl_list_remove(&layout->change.link);
}

static void place(struct wm_layout* layout, struct wm_output* output){
    struct wm_config_output* config = wm_config_find_output(layout->wm_server->wm_config, output->wlr_output->name);
    if(!config || (config->pos_x < WM_CONFIG_POS_MIN || config->pos_y < WM_CONFIG_POS_MIN)){
        wlr_log(WLR_INFO, "Layout: Placing automatically");
        wlr_output_layout_add_auto(layout->wlr_output_layout, output->wlr_output);
    }else{
        wlr_log(WLR_INFO, "Layout: Placing at %d / %d", config->pos_x, config->pos_y);
        wlr_output_layout_add(layout->wlr_output_layout, output->wlr_output, config->pos_x, config->pos_y);
    }
}

static bool is_disabled(struct wm_layout* layout, const char* name){
    struct wm_config_output* config = wm_config_find_output(layout->wm_server->wm_config, name);
    return config && !strcmp(config->name, name) && config->disabled;
}

/* There has to be something to look at */
static bool should_disable(struct wm_layout* layout, const char* name){
    if(!is_disabled(layout, name)) return false;

    struct wm_output* it;
    wl_list_for_each(it, &layout->wm_outputs, link){
        if(!is_disabled(layout, it->wlr_output->name)) return true;
    }
    wl_list_for_each(it, &layout->wm_outputs_paused, link){
        if(it->paused_name && !is_disabled(layout, it->paused_name)) return true;
    }
    return false;
}

static void update_disabled(struct wm_layout* layout){
    if(layout->paused) return;

    struct wm_output *it, *tmp;
    /* On first, at no time there should be none at all */
    wl_list_for_each_safe(it, tmp, &layout->wm_outputs_disabled, link){
        if(should_disable(layout, it->wlr_output->name)) continue;
        it->disabled = false;
        wl_list_remove(&it->link);
        wl_list_insert(&layout->wm_outputs, &it->link);
        wm_output_reconfigure(it);
        place(layout, it);
    }
    wl_list_for_each_safe(it, tmp, &layout->wm_outputs, link){
        if(!should_disable(layout, it->wlr_output->name)) continue;
        it->disabled = true;
        wl_list_remove(&it->link);
        wl_list_insert(&layout->wm_outputs_disabled, &it->link);
        wlr_output_layout_remove(layout->wlr_output_layout, it->wlr_output);
        wm_output_reconfigure(it);
    }
}

static void handle_update_disabled(void* data){
    struct wm_layout* layout = data;
    layout->update_disabled = NULL;
    update_disabled(layout);
}

/* Not within the callbacks of wlroots about outputs coming and going */
static void schedule_update_disabled(struct wm_layout* layout){
    if(layout->update_disabled) return;
    layout->update_disabled = wl_event_loop_add_idle(layout->wm_server->wl_event_loop, handle_update_disabled, layout);
}

void wm_layout_add_output(struct wm_layout* layout, struct wlr_output* out){
    /* Possibly references to a paused output exist, i.e. reuse the instance */
    struct wm_output* output = NULL;
    struct wm_output* it;
    wl_list_for_each(it, &layout->wm_outputs_paused, link){
        if(it->paused_name && !strcmp(it->paused_name, out->name)){
            output = it;
            wl_list_remove(&output->link);
            free(output->paused_name);
            output->paused_name = NULL;
            break;
        }
    }

    if(!output){
        output = calloc(1, sizeof(struct wm_output));
        output->key = -1;
    }

    output->disabled = should_disable(layout, out->name);
    if(!wm_output_init(output, layout->wm_server, layout, out)) return;
    if(output->disabled){
        wl_list_insert(&layout->wm_outputs_disabled, &output->link);
        return;
    }
    wl_list_insert(&layout->wm_outputs, &output->link);

    place(layout, output);
    schedule_update_disabled(layout);
}

void wm_layout_remove_output(struct wm_layout* layout, struct wm_output* output){
    update_paused(layout);
    if(output->disabled){
        output->wlr_output = NULL;
        return;
    }
    if(layout->paused){
        output->paused_name = strdup(output->wlr_output->name);
        wl_list_insert(&layout->wm_outputs_paused, &output->link);
    }

    wlr_output_layout_remove(layout->wlr_output_layout, output->wlr_output);
    output->wlr_output = NULL;
    schedule_update_disabled(layout);
}

void wm_layout_reconfigure(struct wm_layout* layout){
    update_disabled(layout);

    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        wm_output_reconfigure(output);
        place(layout, output);
    }
}

static bool has_changed(struct wm_layout* layout){
    if(!wl_list_empty(&layout->wm_outputs_paused)) return true;

    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        struct wlr_output_layout_output* o = wlr_output_layout_get(layout->wlr_output_layout, output->wlr_output);
        int width, height;
        wlr_output_transformed_resolution(output->wlr_output, &width, &height);

        if(output->key < 0 || !o || o->x != output->layout_x || o->y != output->layout_y ||
                width != output->layout_width || height != output->layout_height ||
                output->wlr_output->scale != output->layout_scale) return true;
    }
    return false;
}

void wm_layout_resume(struct wm_layout* layout){
    if(!layout->paused) return;
    layout->paused = false;

    if(has_changed(layout)){
        wlr_log(WLR_DEBUG, "Layout: Outputs have changed while session was inactive");

        /* These are actually gone */
        wl_list_remove(&layout->wm_outputs_paused);
        wl_list_init(&layout->wm_outputs_paused);
        handle_change(&layout->change, NULL);
    }

    /* wlroots moves the cursor to whichever output is there first */
    wlr_cursor_warp_closest(layout->wm_server->wm_seat->wm_cursor->wlr_cursor, NULL,
            layout->paused_cursor_x, layout->paused_cursor_y);
    schedule_update_disabled(layout);

    /* Clients only know about the previous outputs */
    struct wm_content* content;
    wl_list_for_each(content, &layout->wm_server->wm_contents, link){
        wm_layout_update_content_outputs(layout, content);
    }
    wm_layout_damage_whole(layout);
}

struct wm_output* wm_layout_find_output(struct wm_layout* layout, int key, struct wlr_output* wlr_output){
    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        if((key >= 0 && key == output->key) || (wlr_output && wlr_output == output->wlr_output)) return output;
    }
    wl_list_for_each(output, &layout->wm_outputs_paused, link){
        if(key >= 0 && key == output->key) return output;
    }
    return NULL;
}


void wm_layout_damage_whole(struct wm_layout* layout){
    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        DEBUG_PERFORMANCE(damage, output->key);
        wm_output_damage_whole(output);

        if(layout->refresh_master_output != layout->refresh_scheduled){
            layout->refresh_scheduled = output->key;
        }
        DEBUG_PERFORMANCE(schedule_frame, output->key);
    }

}


void wm_layout_damage_from(struct wm_layout* layout, struct wm_content* content, struct wlr_surface* origin){
    if(wm_content_is_view(content)){
        wm_view_track_surfaces(wm_cast(wm_view, content));
    }

    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        if(!wm_content_is_on_output(content, output)) continue;
        DEBUG_PERFORMANCE(damage, output->key);

        if(!content->lock_enabled && wm_server_is_locked(layout->wm_server)){
            wm_content_damage_output(content, output, NULL);
        }else{
            wm_content_damage_output(content, output, origin);
        }
        DEBUG_PERFORMANCE(schedule_frame, output->key);
    }
}

void wm_layout_damage_output(struct wm_layout* layout, struct wm_output* output, pixman_region32_t* damage, struct wm_content* from){
    wm_output_damage(output, damage);

    struct wm_content* content;
    wl_list_for_each(content, &layout->wm_server->wm_contents, link){
        if(!wm_content_is_composite(content)) continue;
        struct wm_composite* comp = wm_cast(wm_composite, content);
        if(comp->super.z_index > from->z_index && &comp->super != from){
            wm_composite_on_damage_below(comp, output, from, damage);
        }
    }

    if(layout->refresh_master_output != layout->refresh_scheduled){
        layout->refresh_scheduled = output->key;
    }
}

void wm_layout_start_update(struct wm_layout* layout){
    layout->refresh_scheduled = -1;
}
int wm_layout_get_refresh_output(struct wm_layout* layout){
    return layout->refresh_scheduled;
}

struct send_enter_leave_data {
    bool enter;
    struct wm_output* output;
};

static void send_enter_leave_it(struct wlr_surface *surface, int sx, int sy, bool constrained, void *data){
    struct send_enter_leave_data* edata = data;
    if(edata->enter){
        wlr_surface_send_enter(surface, edata->output->wlr_output);
    }else{
        wlr_surface_send_leave(surface, edata->output->wlr_output);
    }
}

void wm_layout_update_content_outputs(struct wm_layout* layout, struct wm_content* content){
    if(!wm_content_is_view(content)) return;
    struct wm_view* view = wm_cast(wm_view, content);

    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        struct send_enter_leave_data data = {
            .enter = wm_content_is_on_output(&view->super, output),
            .output = output};
        wm_view_for_each_surface(view, send_enter_leave_it, &data);
    }
}

void wm_layout_printf(FILE* file, struct wm_layout* layout){
    fprintf(file, "wm_layout\n");
    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        int width, height;
        wlr_output_transformed_resolution(output->wlr_output, &width, &height);
        fprintf(file, "  wm_output: %s (%d x %d) at %d, %d\n", output->wlr_output->name, width, height, output->layout_x, output->layout_y);
    }
}
