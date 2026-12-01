// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include "log.h"
#include "server.h"
#include "util.h"

#ifdef XWAYLAND

static void on_x11_map(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, map);
	struct wlr_xwayland_surface *xs = view->xwayland_surface;
	view->mapped = true;

	if (xs->override_redirect) {
		view->surface_tree = wlr_scene_subsurface_tree_create(view->scene_tree, xs->surface);
		wlr_scene_node_set_position(&view->scene_tree->node, xs->x, xs->y);
		view->client_csd_only = true;
		if (wlr_xwayland_surface_override_redirect_wants_focus(xs))
			view_focus(view, xs->surface);
		return;
	}

	view->surface_tree = wlr_scene_subsurface_tree_create(view->scene_tree, xs->surface);
	view->is_floating = true;
	view->client_csd_only = (xs->decorations != WLR_XWAYLAND_SURFACE_DECORATIONS_ALL);
	view_place_initial(view, xs->width, xs->height);
	if (xs->fullscreen)
		view_set_fullscreen(view, true);
	else if (xs->maximized_horz && xs->maximized_vert)
		view_set_maximized(view, true);
	view_create_foreign_toplevel(view);
	view_focus(view, xs->surface);
}

static void on_x11_unmap(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, unmap);
	view->mapped = false;
	if (view->server->grabbed_view == view) {
		view->server->grabbed_view = NULL;
		view->server->cursor_mode = CURSOR_PASSTHROUGH;
		input_update_snap_preview(view->server, SNAP_NONE, NULL);
	}
	if (view->server->focused_view == view) {
		view->server->focused_view = NULL;
		view_focus_next(view->server);
	}
	view_destroy_foreign_toplevel(view);
	view_update_decorations(view);
	if (view->surface_tree) {
		wlr_scene_node_destroy(&view->surface_tree->node);
		view->surface_tree = NULL;
	}
}

static void on_x11_associate(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, associate);
	view->map.notify = on_x11_map;
	wl_signal_add(&view->xwayland_surface->surface->events.map, &view->map);
	view->unmap.notify = on_x11_unmap;
	wl_signal_add(&view->xwayland_surface->surface->events.unmap, &view->unmap);
}

static void on_x11_dissociate(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, dissociate);
	wl_list_remove(&view->map.link);
	wl_list_remove(&view->unmap.link);
}

static void on_x11_req_configure(struct wl_listener *l, void *d) {
	struct elmira_view *view = wl_container_of(l, view, request_configure);
	struct wlr_xwayland_surface_configure_event *ev = d;
	struct wlr_xwayland_surface *xs = view->xwayland_surface;
	if (!xs->override_redirect && view->mapped)
		view_set_geometry(view, (struct wlr_box){ ev->x, ev->y, ev->width, ev->height });
	else
		wlr_xwayland_surface_configure(xs, ev->x, ev->y, ev->width, ev->height);
}

static void on_x11_req_move(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, request_move);
	view_begin_interactive(view, CURSOR_MOVE, 0);
}

static void on_x11_req_resize(struct wl_listener *l, void *d) {
	struct elmira_view *view = wl_container_of(l, view, request_resize);
	struct wlr_xwayland_resize_event *ev = d;
	view_begin_interactive(view, CURSOR_RESIZE, ev->edges);
}

static void on_x11_req_maximize(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, request_maximize);
	struct wlr_xwayland_surface *xs = view->xwayland_surface;
	view_set_maximized(view, !(xs->maximized_horz && xs->maximized_vert));
}

static void on_x11_req_fullscreen(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, request_fullscreen);
	view_set_fullscreen(view, !view->xwayland_surface->fullscreen);
}

static void on_x11_req_minimize(struct wl_listener *l, void *d) {
	struct elmira_view *view = wl_container_of(l, view, request_minimize);
	struct wlr_xwayland_minimize_event *ev = d;
	view_set_minimized(view, ev->minimize);
}

static void on_x11_req_activate(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, request_activate);
	if (view->mapped) {
		if (view->is_minimized)
			view_set_minimized(view, false);
		view_focus(view, view->xwayland_surface->surface);
	}
}

static void on_x11_set_title(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, set_title);
	view_update_foreign_toplevel(view);
}

static void on_x11_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *view = wl_container_of(l, view, destroy);
	wl_list_remove(&view->associate.link);
	wl_list_remove(&view->dissociate.link);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->request_configure.link);
	wl_list_remove(&view->request_move.link);
	wl_list_remove(&view->request_resize.link);
	wl_list_remove(&view->request_maximize.link);
	wl_list_remove(&view->request_fullscreen.link);
	wl_list_remove(&view->request_minimize.link);
	wl_list_remove(&view->request_activate.link);
	wl_list_remove(&view->set_title.link);
	view_destroy_foreign_toplevel(view);
	wlr_scene_node_destroy(&view->scene_tree->node);
	wl_list_remove(&view->link);
	free(view);
}

static void on_new_x11_surface(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, xwayland_new_surface);
	struct wlr_xwayland_surface *xs = d;

	struct elmira_view *view = elmira_calloc(1, sizeof(*view));
	view->server = server;
	view->is_x11 = true;
	view->is_floating = true;
	view->xwayland_surface = xs;
	view->scene_tree = wlr_scene_tree_create(server->layers[LYR_FLOAT]);
	view->scene_tree->node.data = view;

	view->associate.notify = on_x11_associate;
	wl_signal_add(&xs->events.associate, &view->associate);
	view->dissociate.notify = on_x11_dissociate;
	wl_signal_add(&xs->events.dissociate, &view->dissociate);
	view->destroy.notify = on_x11_destroy;
	wl_signal_add(&xs->events.destroy, &view->destroy);
	view->request_configure.notify = on_x11_req_configure;
	wl_signal_add(&xs->events.request_configure, &view->request_configure);
	view->request_move.notify = on_x11_req_move;
	wl_signal_add(&xs->events.request_move, &view->request_move);
	view->request_resize.notify = on_x11_req_resize;
	wl_signal_add(&xs->events.request_resize, &view->request_resize);
	view->request_maximize.notify = on_x11_req_maximize;
	wl_signal_add(&xs->events.request_maximize, &view->request_maximize);
	view->request_fullscreen.notify = on_x11_req_fullscreen;
	wl_signal_add(&xs->events.request_fullscreen, &view->request_fullscreen);
	view->request_minimize.notify = on_x11_req_minimize;
	wl_signal_add(&xs->events.request_minimize, &view->request_minimize);
	view->request_activate.notify = on_x11_req_activate;
	wl_signal_add(&xs->events.request_activate, &view->request_activate);
	view->set_title.notify = on_x11_set_title;
	wl_signal_add(&xs->events.set_title, &view->set_title);

	wl_list_insert(&server->views, &view->link);
}

static void on_xwayland_ready(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, xwayland_ready);
	wlr_xwayland_set_seat(server->xwayland, server->seat);
	if (server->xwayland->display_name) {
		setenv("DISPLAY", server->xwayland->display_name, 1);
		elmira_log(ELMIRA_LOG_INFO, "XWayland ready on DISPLAY=%s", server->xwayland->display_name);
	}
}

void xwayland_subsystem_init(struct elmira_server *server) {
	server->xwayland = wlr_xwayland_create(server->display, server->compositor, true);
	if (!server->xwayland) {
		elmira_log(ELMIRA_LOG_WARN, "XWayland unavailable; continuing Wayland-only");
		return;
	}
	server->xwayland_ready.notify = on_xwayland_ready;
	wl_signal_add(&server->xwayland->events.ready, &server->xwayland_ready);
	server->xwayland_new_surface.notify = on_new_x11_surface;
	wl_signal_add(&server->xwayland->events.new_surface, &server->xwayland_new_surface);
}

void xwayland_subsystem_finish(struct elmira_server *server) {
	if (!server->xwayland)
		return;
	wl_list_remove(&server->xwayland_ready.link);
	wl_list_remove(&server->xwayland_new_surface.link);
	wlr_xwayland_destroy(server->xwayland);
	server->xwayland = NULL;
}

#endif
