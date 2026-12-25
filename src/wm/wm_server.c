#define _POSIX_C_SOURCE 200809L

#include <assert.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <wayland-server.h>
#include <wlr/backend.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/multi.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_output.h>
#include <wlr/render/allocator.h>
#include <wlr/config.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_ext_data_control_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_export_dmabuf_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/util/log.h>

#ifdef WM_HAS_XWAYLAND
#include <wlr/xwayland.h>
#endif

#include "wm/wm_server.h"
#include "wm/wm_util.h"
#include "wm/wm.h"
#include "wm/wm_seat.h"
#include "wm/wm_cursor.h"
#include "wm/wm_view_xdg.h"
#include "wm/wm_view_layer.h"
#ifdef WM_HAS_XWAYLAND
#include "wm/wm_view_xwayland.h"
#endif
#include "wm/wm_layout.h"
#include "wm/wm_widget.h"
#include "wm/wm_config.h"
#include "wm/wm_output.h"
#include "wm/wm_renderer.h"
#include "wm/wm_idle_inhibit.h"
#include "wm/wm_widget.h"
#include "wm/wm_view.h"
#include "wm/wm_drag.h"


/*
 * Callbacks
 */
static void handle_request_activate(struct wl_listener* listener, void* data){
    struct wm_server* server = wl_container_of(listener, server, request_activate);
    struct wlr_xdg_activation_v1_request_activate_event* event = data;

    /* Only on behalf of the user if the token stems from an input event */
    struct wm_view* view = wm_server_view_for_surface(server, event->surface);
    if(view && view->mapped){
        wm_callback_view_event(view, event->token->seat ? "request_activate" : "request_attention");
    }
}

static void handle_new_input(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New input");

    struct wm_server* server = wl_container_of(listener, server, new_input);
    struct wlr_input_device* input_device = data;

    wm_seat_add_input_device(server->wm_seat, input_device);
}

static void handle_new_virtual_pointer(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New virtual pointer");

    struct wm_server* server = wl_container_of(listener, server, new_virtual_pointer);
    struct wlr_virtual_pointer_v1_new_pointer_event* evt = data;

    wm_seat_add_input_device(server->wm_seat, &evt->new_pointer->pointer.base);

    if(evt->suggested_output){
        wlr_cursor_map_input_to_output(server->wm_seat->wm_cursor->wlr_cursor,
                                       &evt->new_pointer->pointer.base, evt->suggested_output);
    }
}

static void handle_new_virtual_keyboard(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New virtual keyboard");

    struct wm_server* server = wl_container_of(listener, server, new_virtual_keyboard);
    struct wlr_virtual_keyboard_v1* keyboard = data;

    wm_seat_add_input_device(server->wm_seat, &keyboard->keyboard.base);
}

static void handle_new_output(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New output");

    struct wm_server* server = wl_container_of(listener, server, new_output);
    struct wlr_output* output = data;

    wm_layout_add_output(server->wm_layout, output);
}

/*
 * wlroots announces new shell surfaces on creation, i.e. before the client has provided
 * any state (title, app_id, size, anchor, ...). Therefore creation of the view is
 * postponed to the initial commit.
 */
struct wm_new_surface {
    struct wm_server* wm_server;

    /* Either or */
    struct wlr_xdg_toplevel* wlr_xdg_toplevel;
    struct wlr_layer_surface_v1* wlr_layer_surface;

    struct wl_listener commit;
    struct wl_listener destroy;
};

static void new_surface_destroy(struct wm_new_surface* new_surface){
    wl_list_remove(&new_surface->commit.link);
    wl_list_remove(&new_surface->destroy.link);
    free(new_surface);
}

static void new_surface_handle_destroy(struct wl_listener* listener, void* data){
    struct wm_new_surface* new_surface = wl_container_of(listener, new_surface, destroy);
    new_surface_destroy(new_surface);
}

static void new_surface_handle_commit(struct wl_listener* listener, void* data){
    struct wm_new_surface* new_surface = wl_container_of(listener, new_surface, commit);
    struct wm_server* server = new_surface->wm_server;
    struct wlr_xdg_toplevel* wlr_xdg_toplevel = new_surface->wlr_xdg_toplevel;
    struct wlr_layer_surface_v1* wlr_layer_surface = new_surface->wlr_layer_surface;

    if(!(wlr_xdg_toplevel ? wlr_xdg_toplevel->base->initial_commit : wlr_layer_surface->initial_commit)) return;

    new_surface_destroy(new_surface);

    if(wlr_xdg_toplevel){
        struct wm_view_xdg* view = calloc(1, sizeof(struct wm_view_xdg));
        wm_view_xdg_init(view, server, wlr_xdg_toplevel->base);
    }else{
        struct wm_view_layer* view = calloc(1, sizeof(struct wm_view_layer));
        wm_view_layer_init(view, server, wlr_layer_surface);
    }
}

static void handle_new_xdg_toplevel(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New xdg toplevel");

    struct wm_server* server = wl_container_of(listener, server, new_xdg_toplevel);
    struct wlr_xdg_toplevel* toplevel = data;

    wlr_xdg_surface_ping(toplevel->base);

    struct wm_new_surface* new_surface = calloc(1, sizeof(struct wm_new_surface));
    new_surface->wm_server = server;
    new_surface->wlr_xdg_toplevel = toplevel;

    new_surface->commit.notify = new_surface_handle_commit;
    wl_signal_add(&toplevel->base->surface->events.commit, &new_surface->commit);

    new_surface->destroy.notify = new_surface_handle_destroy;
    wl_signal_add(&toplevel->events.destroy, &new_surface->destroy);
}

static void handle_new_layer_surface(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New layer surface");

    struct wm_server* server = wl_container_of(listener, server, new_layer_surface);
    struct wlr_layer_surface_v1* surface = data;

    struct wm_new_surface* new_surface = calloc(1, sizeof(struct wm_new_surface));
    new_surface->wm_server = server;
    new_surface->wlr_layer_surface = surface;

    new_surface->commit.notify = new_surface_handle_commit;
    wl_signal_add(&surface->surface->events.commit, &new_surface->commit);

    new_surface->destroy.notify = new_surface_handle_destroy;
    wl_signal_add(&surface->events.destroy, &new_surface->destroy);
}

static void handle_set_gamma(struct wl_listener* listener, void* data){
    struct wm_server* server = wl_container_of(listener, server, set_gamma);
    const struct wlr_gamma_control_manager_v1_set_gamma_event* event = data;

    struct wm_output* output;
    wl_list_for_each(output, &server->wm_layout->wm_outputs, link){
        if(output->wlr_output == event->output){
            output->gamma_changed = true;
            wlr_output_schedule_frame(output->wlr_output);
        }
    }
}

#ifdef WM_HAS_XWAYLAND
static void handle_new_xwayland_surface(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: New xwayland surface");
    
    struct wm_server* server = wl_container_of(listener, server, new_xwayland_surface);
    struct wlr_xwayland_surface* surface = data;

    wlr_xwayland_surface_ping(surface);

    struct wm_view_xwayland* view = calloc(1, sizeof(struct wm_view_xwayland));
    wm_view_xwayland_init(view, server, surface);
}
#endif

static void handle_new_server_decoration(struct wl_listener* listener, void* data){
    struct wm_server* server = wl_container_of(listener, server, new_server_decoration);
    struct wlr_server_decoration* wlr_deco = data;

    bool found=false;
    struct wm_content* content;
    wl_list_for_each(content, &server->wm_contents, link){
        if(!wm_content_is_view(content)) continue;
        struct wm_view* view = wm_cast(wm_view, content);
        if(!wm_view_is_xdg(view)) continue;
        struct wm_view_xdg* xdg_view = wm_cast(wm_view_xdg, view);
        if(xdg_view->wlr_xdg_surface && xdg_view->wlr_xdg_surface->surface == wlr_deco->surface){
            wm_view_xdg_register_server_decoration(xdg_view, wlr_deco);
            found=true;
            break;
        }
    }

    if(!found){
        wlr_log(WLR_INFO, "Could not find view for server decoration");
    }
}

static void handle_new_xdg_decoration(struct wl_listener* listener, void* data){
    struct wm_server* server = wl_container_of(listener, server, new_xdg_decoration);
    struct wlr_xdg_toplevel_decoration_v1* wlr_deco = data;

    bool found=false;
    struct wm_content* content;
    wl_list_for_each(content, &server->wm_contents, link){
        if(!wm_content_is_view(content)) continue;
        struct wm_view* view = wm_cast(wm_view, content);
        if(!wm_view_is_xdg(view)) continue;
        struct wm_view_xdg* xdg_view = wm_cast(wm_view_xdg, view);
        if(xdg_view->wlr_xdg_surface == wlr_deco->toplevel->base){
            wm_view_xdg_register_decoration(xdg_view, wlr_deco);
            found=true;
            break;
        }
    }

    if(!found){
        /* Usually there is no initial commit yet - in this case the view registers the decoration on creation */
        wlr_log(WLR_DEBUG, "Could not find view for XDG toplevel decoration - setting default");
        wlr_deco->scheduled_mode = server->wm_config->encourage_csd ?
                WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE :
                WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
        if(wlr_deco->toplevel->base->initialized){
            wlr_xdg_surface_schedule_configure(wlr_deco->toplevel->base);
        }
    }

}

/*
 * Terminate as soon as we lose one of the backends, e.g. the host compositor if running
 * nested - wlroots simply destroys the backend in this case
 */
struct wm_backend_listener {
    struct wl_list link; // wm_server::wm_backend_listeners
    struct wm_server* wm_server;
    struct wlr_backend* wlr_backend;
    struct wl_listener destroy;
};

static void backend_listener_destroy(struct wm_backend_listener* backend_listener){
    wl_list_remove(&backend_listener->destroy.link);
    wl_list_remove(&backend_listener->link);
    free(backend_listener);
}

static void handle_backend_destroy(struct wl_listener* listener, void* data){
    struct wm_backend_listener* backend_listener = wl_container_of(listener, backend_listener, destroy);
    struct wm_server* server = backend_listener->wm_server;

    wlr_log(WLR_INFO, "Server: Lost backend - terminating");
    if(backend_listener->wlr_backend == server->wlr_backend){
        wl_list_remove(&server->new_input.link);
        wl_list_remove(&server->new_output.link);
        server->wlr_backend = NULL;
    }
    backend_listener_destroy(backend_listener);

    wl_display_terminate(server->wl_display);
}

static void add_backend_listener(struct wlr_backend* backend, void* data){
    struct wm_server* server = data;

    /* Secondary GPUs may come and go */
    if(wlr_backend_is_drm(backend) && wlr_drm_backend_get_parent(backend)) return;

    struct wm_backend_listener* backend_listener = calloc(1, sizeof(struct wm_backend_listener));
    backend_listener->wm_server = server;
    backend_listener->wlr_backend = backend;
    wl_list_insert(&server->wm_backend_listeners, &backend_listener->link);

    backend_listener->destroy.notify = handle_backend_destroy;
    wl_signal_add(&backend->events.destroy, &backend_listener->destroy);
}

/* The backends were first to register, i.e. outputs are up-to-date already */
static void handle_session_active(struct wl_listener* listener, void* data){
    struct wm_server* server = wl_container_of(listener, server, session_active);
    if(server->wlr_session->active){
        wm_layout_resume(server->wm_layout);
    }
}

static void handle_ready(struct wl_listener* listener, void* data){
    wlr_log(WLR_DEBUG, "Server: Ready");

    wm_callback_ready();
}

static int callback_timer_handler(void* data){
    struct wm_server* server = data;

    if(server->constant_damage_mode == -1){
        wm_layout_damage_whole(server->wm_layout);
        server->constant_damage_mode = 1;
    }else{
        DEBUG_PERFORMANCE(py_start, 0);
        wm_layout_start_update(server->wm_layout);
        wm_callback_update();
        if(server->constant_damage_mode == 1 && wm_layout_get_refresh_output(server->wm_layout) < 0){
            wm_layout_damage_whole(server->wm_layout);
        }
        DEBUG_PERFORMANCE(py_finish, 0);
    }

    return 0;
}

static void apply_constant_damage_mode(struct wm_server* server, int mode){
    if(mode == 1 && server->constant_damage_mode == 0){
        DEBUG_PERFORMANCE(enter_constant_damage, 0);
        wl_event_source_timer_update(server->callback_timer, 1);
        server->constant_damage_mode = -1;
    }else if(mode == 0 && server->constant_damage_mode != 0){
        DEBUG_PERFORMANCE(exit_constant_damage, 0);
        server->constant_damage_mode = 0;
    }
}

static int handle_damage_request(int fd, uint32_t mask, void* data){
    struct wm_server* server = data;

    uint64_t count;
    if(read(fd, &count, sizeof(count)) < 0) return 0;

    int mode = atomic_exchange(&server->damage_mode_requested, -1);
    bool update = atomic_exchange(&server->damage_update_requested, false);
    if(mode >= 0) apply_constant_damage_mode(server, mode);
    if(update) wl_event_source_timer_update(server->callback_timer, 1);

    return 0;
}

/*
 * Python calls this from its own threads, but nothing of libwayland may be used outside of the one running the event loop:
 * Changing a timer while it is dispatching corrupts its timers
 */
void wm_server_set_constant_damage_mode(struct wm_server* server, int mode){
    /* An update is due even if the mode is left again right away */
    if(mode != 0) atomic_store(&server->damage_update_requested, true);
    if(mode == 0 || mode == 1) atomic_store(&server->damage_mode_requested, mode);

    uint64_t one = 1;
    if(write(server->damage_request_fd, &one, sizeof(one)) < 0){
        wlr_log(WLR_ERROR, "Server: Could not request an update");
    }
}


/*
 * Class implementation
 */
void wm_server_init(struct wm_server* server, struct wm_config* config){
    wl_list_init(&server->wm_contents);
    server->wm_config = config;

    /* Display */
    server->wl_display = wl_display_create();
    assert(server->wl_display);

    /* Event loop */
    server->wl_event_loop =
        wl_display_get_event_loop(server->wl_display);
    assert(server->wl_event_loop);

    /* Backend */
    server->wlr_session = NULL;
    server->wlr_backend = wlr_backend_autocreate(server->wl_event_loop, &server->wlr_session);
    assert(server->wlr_backend);

    /* Renderer */
    server->wm_renderer = calloc(1, sizeof(struct wm_renderer));
    wm_renderer_init(server->wm_renderer, server);

    /* Allocator */
    server->wlr_allocator = wlr_allocator_autocreate(server->wlr_backend,
        server->wm_renderer->wlr_renderer);


    /* Compositor and protocols */
    server->wlr_compositor = 
        wlr_compositor_create(server->wl_display, 5, server->wm_renderer->wlr_renderer);
    assert(server->wlr_compositor);

    server->wlr_subcompositor = 
        wlr_subcompositor_create(server->wl_display);

    server->wlr_data_device_manager = wlr_data_device_manager_create(server->wl_display);
    assert(server->wlr_data_device_manager);

    server->wlr_xdg_shell = wlr_xdg_shell_create(server->wl_display, 2);
    assert(server->wlr_xdg_shell);

    server->wlr_layer_shell = wlr_layer_shell_v1_create(server->wl_display, 4);
    assert(server->wlr_layer_shell);

    server->wlr_server_decoration_manager = wlr_server_decoration_manager_create(server->wl_display);

    server->wlr_xdg_decoration_manager = wlr_xdg_decoration_manager_v1_create(server->wl_display);
    assert(server->wlr_xdg_decoration_manager);

    wlr_export_dmabuf_manager_v1_create(server->wl_display);
    wlr_screencopy_manager_v1_create(server->wl_display);
    wlr_data_control_manager_v1_create(server->wl_display);
    wlr_ext_data_control_manager_v1_create(server->wl_display, 1);
    wlr_presentation_create(server->wl_display, server->wlr_backend, 2);
    server->wlr_idle_notifier = wlr_idle_notifier_v1_create(server->wl_display);
    server->wlr_xdg_activation = wlr_xdg_activation_v1_create(server->wl_display);
    assert(server->wlr_idle_notifier && server->wlr_xdg_activation);
    wlr_primary_selection_v1_device_manager_create(server->wl_display);
    server->wlr_gamma_control_manager = wlr_gamma_control_manager_v1_create(server->wl_display);
    assert(server->wlr_gamma_control_manager);
    wlr_viewporter_create(server->wl_display);

#ifdef WM_HAS_XWAYLAND
    server->wlr_xwayland = NULL;
    if(config->enable_xwayland){
        server->wlr_xwayland = wlr_xwayland_create(server->wl_display, server->wlr_compositor, false);
        assert(server->wlr_xwayland);
    }
#endif

    server->wlr_virtual_keyboard_manager = wlr_virtual_keyboard_manager_v1_create(server->wl_display);
    server->wlr_virtual_pointer_manager = wlr_virtual_pointer_manager_v1_create(server->wl_display);


    /* Children */
    server->wm_layout = calloc(1, sizeof(struct wm_layout));
    wm_layout_init(server->wm_layout, server);

    wlr_xdg_output_manager_v1_create(server->wl_display, server->wm_layout->wlr_output_layout);

    server->wm_seat = calloc(1, sizeof(struct wm_seat));
    wm_seat_init(server->wm_seat, server, server->wm_layout);

#ifdef WM_HAS_XWAYLAND
    if(server->wlr_xwayland){
        wlr_xwayland_set_seat(server->wlr_xwayland, server->wm_seat->wlr_seat);
    }
#endif

    server->wm_idle_inhibit = calloc(1, sizeof(struct wm_idle_inhibit));
    wm_idle_inhibit_init(server->wm_idle_inhibit, server);


    /* Additional headless backend for vnc */
    server->wlr_headless_backend = wlr_headless_backend_create(server->wl_event_loop);
    wlr_multi_backend_add(server->wlr_backend, server->wlr_headless_backend);

    wl_list_init(&server->wm_backend_listeners);
    add_backend_listener(server->wlr_backend, server);
    wlr_multi_for_each_backend(server->wlr_backend, add_backend_listener, server);

    /* Handlers */
    server->session_active.notify = handle_session_active;
    if(server->wlr_session){
        wl_signal_add(&server->wlr_session->events.active, &server->session_active);
    }

    server->new_input.notify = handle_new_input;
    wl_signal_add(&server->wlr_backend->events.new_input, &server->new_input);

    server->new_virtual_pointer.notify = handle_new_virtual_pointer;
    wl_signal_add(&server->wlr_virtual_pointer_manager->events.new_virtual_pointer, &server->new_virtual_pointer);

    server->new_virtual_keyboard.notify = handle_new_virtual_keyboard;
    wl_signal_add(&server->wlr_virtual_keyboard_manager->events.new_virtual_keyboard, &server->new_virtual_keyboard);

    server->new_output.notify = handle_new_output;
    wl_signal_add(&server->wlr_backend->events.new_output, &server->new_output);

    server->request_activate.notify = handle_request_activate;
    wl_signal_add(&server->wlr_xdg_activation->events.request_activate, &server->request_activate);

    server->new_xdg_toplevel.notify = handle_new_xdg_toplevel;
    wl_signal_add(&server->wlr_xdg_shell->events.new_toplevel, &server->new_xdg_toplevel);

    server->new_layer_surface.notify = handle_new_layer_surface;
    wl_signal_add(&server->wlr_layer_shell->events.new_surface, &server->new_layer_surface);

    server->new_server_decoration.notify = handle_new_server_decoration;
    wl_signal_add(&server->wlr_server_decoration_manager->events.new_decoration,
                  &server->new_server_decoration);

    server->new_xdg_decoration.notify = handle_new_xdg_decoration;
    wl_signal_add(&server->wlr_xdg_decoration_manager->events.new_toplevel_decoration, &server->new_xdg_decoration);

    server->set_gamma.notify = handle_set_gamma;
    wl_signal_add(&server->wlr_gamma_control_manager->events.set_gamma, &server->set_gamma);

#ifdef WM_HAS_XWAYLAND
    if(server->wlr_xwayland){
        server->new_xwayland_surface.notify = handle_new_xwayland_surface;
        wl_signal_add(&server->wlr_xwayland->events.new_surface, &server->new_xwayland_surface);

       /*
        * Due to the unfortunate handling of XWayland forks via SIGUSR1, we need to be sure not
        * to create any threads before the XWayland server is ready
        */
        server->xwayland_ready.notify = handle_ready;
        wl_signal_add(&server->wlr_xwayland->events.ready, &server->xwayland_ready);
    }
#endif

    server->callback_timer = wl_event_loop_add_timer(
        server->wl_event_loop, callback_timer_handler, server);

    atomic_init(&server->damage_mode_requested, -1);
    atomic_init(&server->damage_update_requested, false);
    server->damage_request_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    assert(server->damage_request_fd >= 0);
    server->damage_request_source = wl_event_loop_add_fd(
        server->wl_event_loop, server->damage_request_fd, WL_EVENT_READABLE, handle_damage_request, server);

    server->lock_perc = 0.0;

    server->wlr_xcursor_manager = NULL;
    wm_server_reconfigure(server);

    server->constant_damage_mode = 0;
}

void wm_server_destroy(struct wm_server* server){
    /* wlroots insists on all listeners being removed prior to destroying an object */
    struct wm_backend_listener* backend_listener, *tmp_listener;
    wl_list_for_each_safe(backend_listener, tmp_listener, &server->wm_backend_listeners, link){
        backend_listener_destroy(backend_listener);
    }
    if(server->wlr_backend){
        wl_list_remove(&server->new_input.link);
        wl_list_remove(&server->new_output.link);
    }
    if(server->wlr_session){
        wl_list_remove(&server->session_active.link);
    }
    wl_list_remove(&server->new_virtual_pointer.link);
    wl_list_remove(&server->new_virtual_keyboard.link);
    wl_list_remove(&server->new_xdg_toplevel.link);
    wl_list_remove(&server->new_layer_surface.link);
    wl_list_remove(&server->new_server_decoration.link);
    wl_list_remove(&server->new_xdg_decoration.link);
    wl_list_remove(&server->set_gamma.link);
    wl_list_remove(&server->request_activate.link);
    wl_event_source_remove(server->callback_timer);
    wl_event_source_remove(server->damage_request_source);
    close(server->damage_request_fd);
    server->damage_request_fd = -1;

#ifdef WM_HAS_XWAYLAND
    if(server->wlr_xwayland){
        wl_list_remove(&server->new_xwayland_surface.link);
        wl_list_remove(&server->xwayland_ready.link);
        wlr_xwayland_destroy(server->wlr_xwayland);
    }
#endif

    /* Destroys all views, then all outputs and input devices */
    wl_display_destroy_clients(server->wl_display);
    if(server->wlr_backend) wlr_backend_destroy(server->wlr_backend);

    /* What is left are widgets and composites */
    struct wm_content* content, *tmp_content;
    wl_list_for_each_safe(content, tmp_content, &server->wm_contents, link){
        wm_content_destroy(content);
        free(content);
    }

    wm_idle_inhibit_destroy(server->wm_idle_inhibit);
    wm_seat_destroy(server->wm_seat);
    wm_layout_destroy(server->wm_layout);
    wlr_allocator_destroy(server->wlr_allocator);
    wm_renderer_destroy(server->wm_renderer);
    wlr_xcursor_manager_destroy(server->wlr_xcursor_manager);
    wm_config_destroy(server->wm_config);

    free(server->wm_idle_inhibit);
    free(server->wm_seat);
    free(server->wm_layout);
    free(server->wm_renderer);

    wl_display_destroy(server->wl_display);
}

void wm_server_surface_at(struct wm_server* server, double at_x, double at_y, 
        struct wlr_surface** result, double* result_sx, double* result_sy, double* result_scale_x, double* result_scale_y){
    struct wm_content* content;
    wl_list_for_each(content, &server->wm_contents, link){
        if(!wm_content_is_view(content)) continue;
        struct wm_view* view = wm_cast(wm_view, content);

        if(!view->mapped) continue;
        if(!view->accepts_input) continue;

        if(wm_content_has_workspace(&view->super)){
            double x, y, w, h;
            wm_content_get_workspace(&view->super, &x, &y, &w, &h);
            if(at_x < x) continue;
            if(at_y < y) continue;
            if(at_x > x+w) continue;
            if(at_y > y+h) continue;
        }

        int width;
        int height;
        wm_view_get_size(view, &width, &height);

        if(width <= 0 || height <=0) continue;

        double display_x, display_y, display_width, display_height;
        wm_content_get_box(content, &display_x, &display_y, &display_width, &display_height);

        double scale_x = display_width/width;
        double scale_y = display_height/height;

        int view_at_x = round((at_x - display_x) / scale_x);
        int view_at_y = round((at_y - display_y) / scale_y);

        double sx;
        double sy;
        struct wlr_surface* surface = wm_view_surface_at(view, view_at_x, view_at_y, &sx, &sy);

        if(surface){
            *result = surface;
            if(result_sx) *result_sx = sx;
            if(result_sy) *result_sy = sy;
            if(result_scale_x) *result_scale_x = scale_x;
            if(result_scale_y) *result_scale_y = scale_y;
            return;
        }
    }

    *result = NULL;
}

struct _view_for_surface_data {
    struct wlr_surface* surface;
    bool result;
};

static void _view_for_surface(struct wlr_surface* surface, int sx, int sy, bool constrained, void* _data){
    struct _view_for_surface_data* data = _data;
    if(surface == data->surface){
        data->result = true;
        return;
    }
}

struct wm_view* wm_server_view_for_surface(struct wm_server* server, struct wlr_surface* surface){
    struct wm_content* content;
    wl_list_for_each(content, &server->wm_contents, link){
        if(!wm_content_is_view(content)) continue;
        struct wm_view* view = wm_cast(wm_view, content);

        struct _view_for_surface_data data = { 0 };
        data.surface = surface;
        wm_view_for_each_surface(view, _view_for_surface, &data);
        if(data.result){
            return view;
        }
    }

    return NULL;
}

struct wm_widget* wm_server_create_widget(struct wm_server* server){
    struct wm_widget* widget = calloc(1, sizeof(struct wm_widget));
    wm_widget_init(widget, server);
    return widget;
}

void wm_server_open_virtual_output(struct wm_server* server, const char* name){
    if(strlen(name) > 23){
        wlr_log(WLR_ERROR, "Cannot create virtual output - name too long");
        return;
    }

    wlr_log(WLR_INFO, "Creating virtual output: %s", name);
    wm_output_override_name(name);

    struct wlr_output* new_output = wlr_headless_add_output(
        server->wlr_headless_backend, 1920, 1280); // Defaults will be overridden by custom modesetting

    if(!new_output){
        wm_output_override_name(NULL);
        wlr_log(WLR_ERROR, "Failed to create virtual output");
        return;
    }
}

void wm_server_close_virtual_output(struct wm_server* server, const char* name){
    bool found = false;
    struct wm_output* output;
    wl_list_for_each(output, &server->wm_layout->wm_outputs, link){
        if(!strcmp(output->wlr_output->name, name) && wlr_output_is_headless(output->wlr_output)){
            found = true;
            break;
        }
    }
    if(found){
        wlr_log(WLR_INFO, "Closing virtual output %s", name);
        wlr_output_destroy(output->wlr_output);
    }else{
        wlr_log(WLR_INFO, "Could not find virtual output %s - not closing", name);
    }
}

void wm_server_update_contents(struct wm_server* server){
    /* Empty or only one element */
    if(server->wm_contents.next == server->wm_contents.prev) return;

    int swapped = 1;
    do {
        swapped = 0;

        struct wl_list* cur1 = server->wm_contents.next;
        struct wl_list* cur2 = cur1->next;
        for(;cur1 != server->wm_contents.prev; 
                cur1 = cur1->next, cur2 = cur2->next){

            struct wm_content* content1 = wl_container_of(cur1, content1, link);
            struct wm_content* content2 = wl_container_of(cur2, content2, link);

            if(wm_content_get_z_index(content1)<wm_content_get_z_index(content2)){
                cur1->prev->next = cur2;
                cur2->next->prev = cur1;

                cur1->next = cur2->next;
                cur2->prev = cur1->prev;

                cur2->next = cur1;
                cur1->prev = cur2;

                cur1 = cur1->prev;
                cur2 = cur1;
                swapped = 1;
            }
        }

    } while(swapped);
}


void wm_server_schedule_update(struct wm_server* server, struct wm_output* from_output){
    if(from_output->key == wm_layout_get_refresh_output(server->wm_layout)){
        wl_event_source_timer_update(server->callback_timer, 1);
    }
}

void wm_server_set_locked(struct wm_server* server, double lock_perc){
    if(fabs(lock_perc - server->lock_perc) < 0.001) return;

    server->lock_perc = lock_perc;
    wm_layout_damage_whole(server->wm_layout);

    if(wm_server_is_locked(server)){
        wm_seat_clear_focus(server->wm_seat);
    }else{
        wm_update_cursor(1, WM_CURSOR_MIN, WM_CURSOR_MIN);
    }
}

bool wm_server_is_locked(struct wm_server* server){
    return server->lock_perc > 0.001;
}

void wm_server_printf(FILE* file, struct wm_server* server){
    fprintf(file, "---- server begin ----\n");

    wm_layout_printf(file, server->wm_layout);

    struct wm_content* content;
    wl_list_for_each(content, &server->wm_contents, link){
        wm_content_printf(file, content);
    }

    fprintf(file, "---- server end ------\n");

}

void wm_server_reconfigure(struct wm_server* server){
    wlr_server_decoration_manager_set_default_mode(
        server->wlr_server_decoration_manager,
        server->wm_config->encourage_csd
            ? WLR_SERVER_DECORATION_MANAGER_MODE_CLIENT
            : WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);

    if(server->wlr_xcursor_manager){
        wlr_xcursor_manager_destroy(server->wlr_xcursor_manager);
    }
    wlr_log(WLR_DEBUG, "Loading cursor theme %s", server->wm_config->xcursor_theme);
    server->wlr_xcursor_manager = wlr_xcursor_manager_create(server->wm_config->xcursor_theme, server->wm_config->xcursor_size);
    assert(server->wlr_xcursor_manager);

#ifdef WM_HAS_XWAYLAND
    struct wlr_xcursor* xcursor = wlr_xcursor_manager_get_xcursor(server->wlr_xcursor_manager, "left_ptr", 1);
    if(server->wlr_xwayland && xcursor){
        struct wlr_xcursor_image* image = xcursor->images[0];
        wlr_xwayland_set_cursor(server->wlr_xwayland,
                wlr_xcursor_image_get_buffer(image), image->hotspot_x, image->hotspot_y);
    }
#endif

}
