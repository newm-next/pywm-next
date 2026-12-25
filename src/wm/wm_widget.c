#define _POSIX_C_SOURCE 200809L

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "wm/wm_widget.h"
#include "wm/wm_server.h"
#include "wm/wm_output.h"
#include "wm/wm_renderer.h"
#include "wm/wm_layout.h"

#include "wm/wm_util.h"

struct wm_content_vtable wm_widget_vtable;

void wm_widget_init(struct wm_widget* widget, struct wm_server* server){
    wm_content_init(&widget->super, server);
    widget->super.vtable = &wm_widget_vtable;

    widget->wlr_texture = NULL;

    widget->primitive.name = NULL;
    widget->primitive.params_int = NULL;
    widget->primitive.params_float = NULL;
}

static void wm_widget_destroy(struct wm_content* super){
    struct wm_widget* widget = wm_cast(wm_widget, super);
    wlr_texture_destroy(widget->wlr_texture);

    free(widget->primitive.name);
    free(widget->primitive.params_int);
    free(widget->primitive.params_float);

    wm_content_base_destroy(super);
}

void wm_widget_set_pixels(struct wm_widget* widget, uint32_t format, uint32_t stride, uint32_t width, uint32_t height, const void* data){
    wlr_texture_destroy(widget->wlr_texture);
    widget->wlr_texture = wlr_texture_from_pixels(widget->super.wm_server->wm_renderer->wlr_renderer,
            format, stride, width, height, data);
    wm_widget_set_primitive(widget, NULL, 0, NULL, 0, NULL);

    wm_layout_damage_from(widget->super.wm_server->wm_layout, &widget->super, NULL);
}

/*
 * rounded_corners_border: two colors (4 each), angle, radius, width
 * reactive_border: the same, space around it, and where it is lit
 *
 * If only colors and light change, nothing within has to be repainted
 */
#define BORDER_N_PARAMS 11
#define BORDER_RADIUS 9
#define BORDER_WIDTH 10
#define REACTIVE_BORDER_N_PARAMS 16
#define REACTIVE_BORDER_MARGIN 11

static bool is_recolored_border(struct wm_widget* widget, const char* name, int n_params_float, const float* params_float){
    if(!name || !widget->primitive.name || strcmp(name, widget->primitive.name) || n_params_float != widget->primitive.n_params_float) return false;

    bool reactive = !strcmp(name, "reactive_border") && n_params_float == REACTIVE_BORDER_N_PARAMS;
    if(!reactive && (strcmp(name, "rounded_corners_border") || n_params_float != BORDER_N_PARAMS)) return false;

    const float* old = widget->primitive.params_float;
    return params_float[BORDER_RADIUS] == old[BORDER_RADIUS] && params_float[BORDER_WIDTH] == old[BORDER_WIDTH] &&
        (!reactive || params_float[REACTIVE_BORDER_MARGIN] == old[REACTIVE_BORDER_MARGIN]);
}

static void damage_border(struct wm_widget* widget){
    struct wm_content* content = &widget->super;
    struct wm_layout* layout = content->wm_server->wm_layout;
    float margin = widget->primitive.n_params_float == REACTIVE_BORDER_N_PARAMS ? widget->primitive.params_float[REACTIVE_BORDER_MARGIN] : 0.;
    int width = ceil(margin + widget->primitive.params_float[BORDER_WIDTH]) + 2;
    int radius = ceil(margin + widget->primitive.params_float[BORDER_RADIUS]) + 2;
    if(radius < width) radius = width;

    struct wm_output* output;
    wl_list_for_each(output, &layout->wm_outputs, link){
        if(!wm_content_is_on_output(content, output)) continue;

        double scale = output->wlr_output->scale;
        double x, y, w, h;
        wm_content_get_box(content, &x, &y, &w, &h);
        int x0 = floor((x - output->layout_x) * scale), y0 = floor((y - output->layout_y) * scale);
        int x1 = ceil((x - output->layout_x + w) * scale), y1 = ceil((y - output->layout_y + h) * scale);

        pixman_region32_t region, inner;
        pixman_region32_init_rect(&region, x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0);
        pixman_region32_init(&inner);
        if(x1 - x0 > 2*radius && y1 - y0 > 2*radius){
            pixman_region32_union_rect(&inner, &inner, x0 + radius, y0 + width, x1 - x0 - 2*radius, y1 - y0 - 2*width);
            pixman_region32_union_rect(&inner, &inner, x0 + width, y0 + radius, x1 - x0 - 2*width, y1 - y0 - 2*radius);
            pixman_region32_subtract(&region, &region, &inner);
        }
        if(wm_content_has_workspace(content)){
            wm_content_get_workspace(content, &x, &y, &w, &h);
            x0 = floor((x - output->layout_x) * scale);
            y0 = floor((y - output->layout_y) * scale);
            pixman_region32_intersect_rect(&region, &region, x0, y0,
                    ceil((x - output->layout_x + w) * scale) - x0, ceil((y - output->layout_y + h) * scale) - y0);
        }
        wm_layout_damage_output(layout, output, &region, content);
        pixman_region32_fini(&inner);
        pixman_region32_fini(&region);
    }
}

void wm_widget_set_primitive(struct wm_widget* widget, char* name, int n_params_int, int* params_int, int n_params_float, float* params_float){
    bool recolored = is_recolored_border(widget, name, n_params_float, params_float);

    if(widget->primitive.name) free(widget->primitive.name);
    if(widget->primitive.params_int) free(widget->primitive.params_int);
    if(widget->primitive.params_float) free(widget->primitive.params_float);

    widget->primitive.name = NULL;
    widget->primitive.params_int = NULL;
    widget->primitive.params_float = NULL;

    widget->primitive.name = name;
    widget->primitive.params_int = params_int;
    widget->primitive.params_float = params_float;

    widget->primitive.n_params_int = n_params_int;
    widget->primitive.n_params_float = n_params_float;

    if(name && widget->wlr_texture){
        wlr_texture_destroy(widget->wlr_texture);
        widget->wlr_texture = NULL;
    }

    if(recolored){
        damage_border(widget);
    }else{
        wm_layout_damage_from(widget->super.wm_server->wm_layout, &widget->super, NULL);
    }
}


static void wm_widget_render(struct wm_content* super, struct wm_output* output, pixman_region32_t* output_damage, struct timespec now){
    struct wm_widget* widget = wm_cast(wm_widget, super);

    double display_x, display_y, display_w, display_h;
    wm_content_get_box(&widget->super, &display_x, &display_y, &display_w, &display_h);

    struct wlr_box box = {
        .x = round((display_x - output->layout_x) * output->wlr_output->scale),
        .y = round((display_y - output->layout_y) * output->wlr_output->scale),
        .width = round(display_w * output->wlr_output->scale),
        .height = round(display_h * output->wlr_output->scale)};

    if (widget->wlr_texture){

        double mask_x, mask_y, mask_w, mask_h;
        wm_content_get_mask(&widget->super, &mask_x, &mask_y, &mask_w, &mask_h);

        struct wlr_box mask = {
            .x = round((display_x - output->layout_x + mask_x) * output->wlr_output->scale),
            .y = round((display_y - output->layout_y + mask_y) * output->wlr_output->scale),
            .width = round(mask_w * output->wlr_output->scale),
            .height = round(mask_h * output->wlr_output->scale)};

        double corner_radius =
            wm_content_get_corner_radius(&widget->super) * output->wlr_output->scale;

        wm_renderer_render_texture_at(
                output->wm_server->wm_renderer, output_damage,
                NULL, widget->wlr_texture, &box,
                wm_content_get_opacity(super), &mask, corner_radius,
                super->lock_enabled ? 0.0 : super->wm_server->lock_perc);
    }else if(widget->primitive.name){
#ifdef WM_CUSTOM_RENDERER
        wm_renderer_select_primitive_shader(output->wm_server->wm_renderer, widget->primitive.name);
        if(!wm_renderer_check_primitive_params(output->wm_server->wm_renderer, widget->primitive.n_params_int, widget->primitive.n_params_float)){
            return;
        }
        /* Without the pywm renderer primitives are plain rectangles, better no shadow at all then */
        if(output->wm_server->wm_renderer->mode == WM_RENDERER_WLR && !strcmp(widget->primitive.name, "shadow")) return;

        wm_renderer_render_primitive(output->wm_server->wm_renderer, output_damage, &box,
                wm_content_get_opacity(super) * (1. - (super->lock_enabled ? 0.0 : super->wm_server->lock_perc)),
                wm_content_get_corner_radius(super) * output->wlr_output->scale,
                widget->primitive.params_int, widget->primitive.params_float);
#endif
    }
}

static void wm_widget_printf(FILE* file, struct wm_content* super){
    struct wm_widget* widget = wm_cast(wm_widget, super);
    fprintf(file, "wm_widget (%f, %f - %f, %f)\n", widget->super.display_x, widget->super.display_y, widget->super.display_width, widget->super.display_height);
}

struct wm_content_vtable wm_widget_vtable = {
    .destroy = &wm_widget_destroy,
    .render = &wm_widget_render,
    .damage_output = NULL,
    .printf = &wm_widget_printf
};
