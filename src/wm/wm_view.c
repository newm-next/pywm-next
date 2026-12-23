#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdlib.h>
#include <wayland-server.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>

#include <wlr/types/wlr_presentation_time.h>
#include "wm/wm_view.h"
#include "wm/wm_seat.h"
#include "wm/wm_output.h"
#include "wm/wm_renderer.h"
#include "wm/wm_server.h"
#include "wm/wm_layout.h"
#include "wm/wm.h"

#include "wm/wm_util.h"

struct wm_content_vtable wm_view_vtable;

void wm_view_base_init(struct wm_view* view, struct wm_server* server){
    wm_content_init(&view->super, server);

    view->super.vtable = &wm_view_vtable;

    /* Abstract class */
    view->vtable = NULL;

    view->floating = false;
    view->mapped = false;
    view->inhibiting_idle = false;
    view->accepts_input = true;

    view->shows_csd = false;

    wl_array_init(&view->surfaces);
    wl_array_init(&view->surfaces_changed);
}

static void wm_view_base_destroy(struct wm_content* super){
    struct wm_view* view = wm_cast(wm_view, super);

    (view->vtable->destroy)(view);
    wl_array_release(&view->surfaces);
    wl_array_release(&view->surfaces_changed);
    wm_content_base_destroy(super);
}

bool wm_content_is_view(struct wm_content* content){
    return content->vtable == &wm_view_vtable;
}

bool wm_view_shows_csd(struct wm_view* view){
    return view->shows_csd;
}

void wm_view_set_inhibiting_idle(struct wm_view* view, bool inhibiting_idle){
    view->inhibiting_idle = inhibiting_idle;
}
bool wm_view_is_inhibiting_idle(struct wm_view* view){
    return view->inhibiting_idle;
}

struct render_data {
    struct wm_output *output;
    pixman_region32_t* damage;
    struct timespec when;
    double x;
    double y;
    double x_scale;
    double y_scale;
    double opacity;
    double corner_radius;
    double lock_perc;
    double mask_x;
    double mask_y;
    double mask_w;
    double mask_h;
};


static void render_surface(struct wlr_surface *surface, int sx, int sy,
        bool constrained, void *data) {
    struct render_data *rdata = data;
    struct wm_output *output = rdata->output;

    struct wlr_texture *texture = wlr_surface_get_texture(surface);
    if (!texture) {
        return;
    }

    struct wlr_box box = {
        .x = round((rdata->x + sx * rdata->x_scale) * output->wlr_output->scale),
        .y = round((rdata->y + sy * rdata->y_scale) * output->wlr_output->scale),
        .width = round(surface->current.width * rdata->x_scale *
                output->wlr_output->scale),
        .height = round(surface->current.height * rdata->y_scale *
                output->wlr_output->scale)};
    struct wlr_box mask = {
        .x = round(rdata->mask_x * output->wlr_output->scale),
        .y = round(rdata->mask_y * output->wlr_output->scale),
        .width = round(rdata->mask_w * output->wlr_output->scale),
        .height = round(rdata->mask_h * output->wlr_output->scale)};

    double corner_radius = rdata->corner_radius * output->wlr_output->scale;
    if(!constrained){
        mask.x = box.x;
        mask.y = box.y;
        mask.width = box.width;
        mask.height = box.height;
        corner_radius = 0;
    }

    if((box.x + box.width < 0) ||
       (box.x > output->wlr_output->width) ||
       (box.y + box.height < 0) ||
       (box.y > output->wlr_output->height) ||
       (mask.x + mask.width < 0) ||
       (mask.x > output->wlr_output->width) ||
       (mask.y + mask.height < 0) ||
       (mask.y > output->wlr_output->height) ||
       abs(box.width) < 0.1 ||
       abs(box.height) < 0.1
    ){
        /* Surface is not visible */
        return;
    }

    wm_renderer_render_texture_at(output->wm_server->wm_renderer, rdata->damage, surface, texture, &box,
                                  rdata->opacity,
                                  &mask,
                                  corner_radius, rdata->lock_perc);

    /* Notify client */
    wlr_presentation_surface_textured_on_output(surface, output->wlr_output);
    wlr_surface_send_frame_done(surface, &rdata->when);
}


static void wm_view_render(struct wm_content* super, struct wm_output* output, pixman_region32_t* output_damage, struct timespec now){
    struct wm_view* view = wm_cast(wm_view, super);

    if (!view->mapped) {
        return;
    }

    int width, height;
    wm_view_get_size(view, &width, &height);

    double display_x, display_y, display_width, display_height;
    wm_content_get_box(&view->super, &display_x, &display_y, &display_width,
            &display_height);
    double mask_x, mask_y, mask_w, mask_h;
    wm_content_get_mask(&view->super, &mask_x, &mask_y, &mask_w, &mask_h);
    double corner_radius = wm_content_get_corner_radius(&view->super);

    double x_scale = width > 1 ? display_width / width : 0;
    double y_scale = width > 1 ? display_height / height : 0;

    // Firefox starts off as a 1x1 view which causes subsurfaces to be scaled up,
    // that's why we require at least size 2x2 for the root surface
    struct render_data rdata = {
        .output = output,
        .when = now,
        .damage = output_damage,
        .x = display_x - output->layout_x,
        .y = display_y - output->layout_y,
        .opacity = wm_content_get_opacity(&view->super),
        .x_scale = x_scale,
        .y_scale = y_scale,
        .corner_radius = corner_radius,
        .lock_perc = view->super.lock_enabled ? 0.0 : view->super.wm_server->lock_perc,
        .mask_x = display_x - output->layout_x + mask_x,
        .mask_y = display_y - output->layout_y + mask_y,
        .mask_w = mask_w,
        .mask_h = mask_h
    };


    wm_view_for_each_surface(view, render_surface, &rdata);
}


struct damage_data {
    struct wm_content *owner;
    struct wm_output *output;
    double x;
    double y;
    double x_scale;
    double y_scale;
    double ws_x;
    double ws_y;
    double ws_w;
    double ws_h;
    struct wlr_surface* origin;
};

struct wm_view_surface {
    struct wlr_surface* surface; // Only for comparison, might not exist anymore
    int sx, sy;
    int width, height;
};

static void track_surface(struct wlr_surface* surface, int sx, int sy, bool constrained, void* data){
    struct wl_array* surfaces = data;
    struct wm_view_surface* s = wl_array_add(surfaces, sizeof(struct wm_view_surface));
    if(!s) return;

    *s = (struct wm_view_surface){
        .surface = surface, .sx = sx, .sy = sy,
        .width = surface->current.width, .height = surface->current.height
    };
}

static bool same_surface(struct wm_view_surface* a, struct wm_view_surface* b){
    return a->surface == b->surface && a->sx == b->sx && a->sy == b->sy && a->width == b->width && a->height == b->height;
}

static void add_surfaces(struct wl_array* dest, struct wm_view_surface* surfaces, size_t n){
    if(n == 0) return;
    void* p = wl_array_add(dest, n * sizeof(struct wm_view_surface));
    if(p) memcpy(p, surfaces, n * sizeof(struct wm_view_surface));
}

void wm_view_track_surfaces(struct wm_view* view){
    struct wl_array current;
    wl_array_init(&current);
    wm_view_for_each_surface(view, track_surface, &current);

    struct wm_view_surface* a = view->surfaces.data;
    struct wm_view_surface* b = current.data;
    size_t n_a = view->surfaces.size / sizeof(struct wm_view_surface);
    size_t n_b = current.size / sizeof(struct wm_view_surface);

    /* Skip what is the same at the beginning and at the end */
    while(n_a > 0 && n_b > 0 && same_surface(a, b)){
        a++; n_a--;
        b++; n_b--;
    }
    while(n_a > 0 && n_b > 0 && same_surface(a + n_a - 1, b + n_b - 1)){
        n_a--;
        n_b--;
    }

    view->surfaces_changed.size = 0;
    add_surfaces(&view->surfaces_changed, a, n_a);
    add_surfaces(&view->surfaces_changed, b, n_b);

    wl_array_release(&view->surfaces);
    view->surfaces = current;
}

static void damage_box(struct damage_data* ddata, struct wm_view_surface* surface){
    double scale = ddata->output->wlr_output->scale;
    double x = (ddata->x + surface->sx * ddata->x_scale) * scale;
    double y = (ddata->y + surface->sy * ddata->y_scale) * scale;
    double width = surface->width * ddata->x_scale * scale;
    double height = surface->height * ddata->y_scale * scale;

    pixman_region32_t region;
    pixman_region32_init_rect(&region, floor(x), floor(y), ceil(x + width) - floor(x), ceil(y + height) - floor(y));
    if(ddata->ws_w > 0.){
        double ws_x = ddata->ws_x * scale, ws_y = ddata->ws_y * scale;
        pixman_region32_intersect_rect(&region, &region, floor(ws_x), floor(ws_y),
                                       ceil(ws_x + ddata->ws_w * scale) - floor(ws_x),
                                       ceil(ws_y + ddata->ws_h * scale) - floor(ws_y));
    }

    wm_layout_damage_output(ddata->output->wm_layout, ddata->output, &region, ddata->owner);
    pixman_region32_fini(&region);
}

static void damage_surface(struct wlr_surface *surface, int sx, int sy,
        bool constrained, void *data) {
    struct damage_data *ddata = data;
    struct wm_output *output = ddata->output;

    if(ddata->origin && ddata->origin != surface) return;

    double x = (ddata->x + sx * ddata->x_scale) * output->wlr_output->scale;
    double y = (ddata->y + sy * ddata->y_scale) * output->wlr_output->scale;
    double width = surface->current.width * ddata->x_scale * output->wlr_output->scale;
    double height = surface->current.height * ddata->y_scale * output->wlr_output->scale;

    double ws_x = ddata->ws_x * output->wlr_output->scale;
    double ws_y = ddata->ws_y * output->wlr_output->scale;
    double ws_w = ddata->ws_w * output->wlr_output->scale;
    double ws_h = ddata->ws_h * output->wlr_output->scale;

    struct wlr_box box = {
        .x = floor(x),
        .y = floor(y),
        .width = ceil(x + width) - floor(x),
        .height = ceil(y + height) - floor(y)};

    pixman_region32_t region;
    pixman_region32_init(&region);

    wlr_surface_get_effective_damage(surface, &region);

    /* origin == NULL means damage everything
     * Also clients occasionally send empty damages (Firefox, Kitty e.g.) - take this to mean damage everything */
    if(!ddata->origin || !pixman_region32_not_empty(&region)){
        pixman_region32_t region;
        pixman_region32_init(&region);

        pixman_region32_union_rect(&region, &region,
                box.x, box.y, box.width, box.height);

        if(ws_w > 0.){
            pixman_region32_intersect_rect(&region, &region,
                                           floor(ws_x),
                                           floor(ws_y),
                                           ceil(ws_x + ws_w) - floor(ws_x),
                                           ceil(ws_y + ws_h) - floor(ws_y));
        }

        wm_layout_damage_output(output->wm_layout, output, &region, ddata->owner);
        pixman_region32_fini(&region);
    }


    /* effective damage might go beyond box, so do this even if origin == NULL */
    if(pixman_region32_not_empty(&region)){
        wlr_region_scale_xy(&region, &region,
                            ddata->x_scale * output->wlr_output->scale,
                            ddata->y_scale * output->wlr_output->scale);

        pixman_region32_translate(&region, box.x, box.y);

        if(ws_w > 0.){
            pixman_region32_intersect_rect(&region, &region,
                                           floor(ws_x),
                                           floor(ws_y),
                                           ceil(ws_x + ws_w) - floor(ws_x),
                                           ceil(ws_y + ws_h) - floor(ws_y));
        }
        wm_layout_damage_output(output->wm_layout, output, &region, ddata->owner);
        pixman_region32_fini(&region);
    }
}

static void wm_view_damage_output(struct wm_content* super, struct wm_output* output, struct wlr_surface* origin){
    struct wm_view* view = wm_cast(wm_view, super);

    int width, height;
    wm_view_get_size(view, &width, &height);

    if (width <= 0 || height <= 0) {
        return;
    }

    double display_x, display_y, display_width, display_height;
    wm_content_get_box(&view->super, &display_x, &display_y, &display_width,
            &display_height);

    double workspace_x = 0., workspace_y = 0., workspace_w = -1., workspace_h = -1.;
    if(wm_content_has_workspace(&view->super)){
        wm_content_get_workspace(&view->super, &workspace_x, &workspace_y, &workspace_w, &workspace_h);
    }

    struct damage_data ddata = {
        .owner = super,
        .output = output,
        .x = display_x - output->layout_x,
        .y = display_y - output->layout_y,
        .x_scale = display_width / width,
        .y_scale = display_height / height,
        .origin = origin,
        .ws_x = workspace_x - output->layout_x,
        .ws_y = workspace_y - output->layout_y,
        .ws_w = workspace_w,
        .ws_h = workspace_h
    };

    wm_view_for_each_surface(view, damage_surface, &ddata);

    struct wm_view_surface* changed;
    wl_array_for_each(changed, &view->surfaces_changed){
        damage_box(&ddata, changed);
    }
}

static void print_surface(struct wlr_surface *surface, int sx, int sy, bool constrained,
        void *data) {
    FILE* file = data;
    fprintf(file, "  surface (%d, %d%s) of size %d, %d: %p\n", sx, sy, constrained ? " constrained" : "", surface->current.width, surface->current.height, surface);
}

static void wm_view_printf(FILE* file, struct wm_content* super){
    struct wm_view* view = wm_cast(wm_view, super);
    const char* title;
    const char* app_id;
    const char* role;
    pid_t pid;
    uid_t uid;
    gid_t gid;
    int width;
    int height;
    wm_view_get_info(view, &title, &app_id, &role);
    wm_view_get_credentials(view, &pid, &uid, &gid);
    wm_view_get_size(view, &width, &height);

    int ox, oy;
    wm_view_get_offset(view, &ox, &oy);

    fprintf(file, "wm_view: %s, %s, %s, %d (%f, %f - %f, %f) of size %d, %d (offset = %d, %d)\n",
            title, app_id, role, pid, view->super.display_x, view->super.display_y, view->super.display_width, view->super.display_height,
            width, height, ox, oy);

    wm_view_for_each_surface(view, print_surface, file);

    wm_view_structure_printf(file, view);
}


struct wm_content_vtable wm_view_vtable = {
    .destroy = &wm_view_base_destroy,
    .render = &wm_view_render,
    .damage_output = &wm_view_damage_output,
    .printf = &wm_view_printf
};
