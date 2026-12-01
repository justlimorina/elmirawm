// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <string.h>
#include "config_loader.h"
#include "log.h"
#include "render_titlebar.h"
#include "server.h"
#include "util.h"

static bool buffer_passthrough(struct wlr_scene_buffer *buf, double *sx, double *sy) {
	(void)buf;
	(void)sx;
	(void)sy;
	return false;
}

const char *view_get_title(struct elmira_view *view) {
	if (!view)
		return "";
	if (!view->is_x11)
		return (view->xdg_toplevel && view->xdg_toplevel->title) ? view->xdg_toplevel->title : "";
#ifdef XWAYLAND
	return (view->xwayland_surface && view->xwayland_surface->title) ? view->xwayland_surface->title : "";
#else
	return "";
#endif
}

const char *view_get_app_id(struct elmira_view *view) {
	if (!view)
		return "";
	if (!view->is_x11)
		return (view->xdg_toplevel && view->xdg_toplevel->app_id) ? view->xdg_toplevel->app_id : "";
#ifdef XWAYLAND
	return (view->xwayland_surface && view->xwayland_surface->class) ? view->xwayland_surface->class : "";
#else
	return "";
#endif
}

struct wlr_surface *view_get_wlr_surface(struct elmira_view *view) {
	if (!view)
		return NULL;
	if (!view->is_x11)
		return view->xdg_toplevel ? view->xdg_toplevel->base->surface : NULL;
#ifdef XWAYLAND
	return view->xwayland_surface ? view->xwayland_surface->surface : NULL;
#else
	return NULL;
#endif
}

void view_update_decorations(struct elmira_view *view) {
	if (!view || !view->scene_tree)
		return;
	bool show = view->mapped && !view->is_minimized &&
	            !view->is_fullscreen && !view->is_maximized && !view->client_csd_only;
	if (!show || view->geom.width <= 0 || view->geom.height <= 0) {
		if (view->shadow_buf)
			wlr_scene_node_set_enabled(&view->shadow_buf->node, false);
		if (view->border_buf)
			wlr_scene_node_set_enabled(&view->border_buf->node, false);
		return;
	}

	double scale = output_scale_for_box(view->server, &view->geom);
	int active = (view == view->server->focused_view);
	const int margin = 16;

	if (!view->shadow_buf) {
		view->shadow_buf = wlr_scene_buffer_create(view->scene_tree, NULL);
		view->shadow_buf->point_accepts_input = buffer_passthrough;
		wlr_scene_node_lower_to_bottom(&view->shadow_buf->node);
	}
	struct wlr_buffer *sbuf = render_shadow_buffer(view->geom.width, view->geom.height, active, scale);
	if (sbuf) {
		wlr_scene_buffer_set_buffer(view->shadow_buf, sbuf);
		wlr_scene_buffer_set_dest_size(view->shadow_buf,
			view->geom.width + 2 * margin, view->geom.height + 2 * margin);
		wlr_scene_node_set_position(&view->shadow_buf->node, -margin, -margin);
		wlr_scene_node_set_enabled(&view->shadow_buf->node, true);
		wlr_buffer_drop(sbuf);
	}

	if (!view->border_buf) {
		view->border_buf = wlr_scene_buffer_create(view->scene_tree, NULL);
		view->border_buf->point_accepts_input = buffer_passthrough;
		wlr_scene_node_raise_to_top(&view->border_buf->node);
	}
	const float *col = active ? g_config.active_border_color : g_config.inactive_border_color;
	struct wlr_buffer *bbuf = render_border_buffer(view->geom.width, view->geom.height,
		g_config.border_width, col, (double)g_config.border_radius, scale);
	if (bbuf) {
		wlr_scene_buffer_set_buffer(view->border_buf, bbuf);
		wlr_scene_buffer_set_dest_size(view->border_buf, view->geom.width, view->geom.height);
		wlr_scene_node_set_position(&view->border_buf->node, 0, 0);
		wlr_scene_node_set_enabled(&view->border_buf->node, true);
		wlr_buffer_drop(bbuf);
	}
}

void view_refresh_all_decorations(struct elmira_server *server) {
	struct elmira_view *view;
	wl_list_for_each(view, &server->views, link)
		view_update_decorations(view);
}

void view_set_geometry(struct elmira_view *view, struct wlr_box box) {
	if (!view)
		return;
	if (box.width < 64) box.width = 64;
	if (box.height < 64) box.height = 64;
	view->geom = box;
	wlr_scene_node_set_position(&view->scene_tree->node, box.x, box.y);

	if (!view->is_x11 && view->xdg_toplevel) {
		wlr_xdg_toplevel_set_size(view->xdg_toplevel, box.width, box.height);
	}
#ifdef XWAYLAND
	else if (view->is_x11 && view->xwayland_surface) {
		wlr_xwayland_surface_configure(view->xwayland_surface,
			(int16_t)box.x, (int16_t)box.y, (uint16_t)box.width, (uint16_t)box.height);
	}
#endif
	view_update_decorations(view);
}

static bool position_overlaps_existing(struct elmira_server *server, struct elmira_view *self, int x, int y) {
	struct elmira_view *other;
	wl_list_for_each(other, &server->views, link) {
		if (other == self || !other->mapped || other->is_minimized)
			continue;
		if (abs(other->geom.x - x) < 20 && abs(other->geom.y - y) < 20)
			return true;
	}
	return false;
}

void view_place_initial(struct elmira_view *view, int pref_w, int pref_h) {
	struct elmira_output *out = view->output ? view->output : output_pick_active(view->server);
	view->output = out;
	if (!out)
		return;

	struct wlr_box wa = out->usable_area;
	int gap = g_config.gaps > 0 ? g_config.gaps : 4;
	int w = (pref_w > 0) ? pref_w : (wa.width * 2) / 3;
	int h = (pref_h > 0) ? pref_h : (wa.height * 3) / 4;

	if (w > wa.width - 2 * gap) w = wa.width - 2 * gap;
	if (h > wa.height - 2 * gap) h = wa.height - 2 * gap;
	if (w < 320 && wa.width >= 320) w = 320;
	if (h < 240 && wa.height >= 240) h = 240;

	int x = wa.x + (wa.width - w) / 2;
	int y = wa.y + (wa.height - h) / 2;

	/* Never spawn floating windows at (0,0) when usable_area starts at 0 */
	if (x == 0 && wa.width > w + 2 * gap) x = wa.x + gap;
	if (y == 0 && wa.height > h + 2 * gap) y = wa.y + gap;

	for (int step = 0; step < 8 && position_overlaps_existing(view->server, view, x, y); step++) {
		x += 32;
		y += 32;
		if (x + w > wa.x + wa.width - gap) x = wa.x + gap + (step * 16) % 64;
		if (y + h > wa.y + wa.height - gap) y = wa.y + gap + (step * 16) % 64;
	}

	elmira_log(ELMIRA_LOG_DEBUG, "placed view '%s' at (%d,%d) %dx%d",
		view_get_title(view), x, y, w, h);
	view_set_geometry(view, (struct wlr_box){ .x = x, .y = y, .width = w, .height = h });
}

static void deactivate_view(struct elmira_view *prev) {
	if (!prev)
		return;
	if (!prev->is_x11 && prev->xdg_toplevel)
		wlr_xdg_toplevel_set_activated(prev->xdg_toplevel, false);
#ifdef XWAYLAND
	else if (prev->is_x11 && prev->xwayland_surface)
		wlr_xwayland_surface_activate(prev->xwayland_surface, false);
#endif
	view_update_foreign_toplevel(prev);
}

void view_focus(struct elmira_view *view, struct wlr_surface *surface) {
	struct elmira_server *server = view ? view->server : NULL;
	if (!view || !server || view->is_minimized)
		return;

	struct elmira_view *prev = server->focused_view;
	if (prev && prev != view)
		deactivate_view(prev);

	server->focused_view = view;
	wl_list_remove(&view->link);
	wl_list_insert(&server->views, &view->link);
	wlr_scene_node_raise_to_top(&view->scene_tree->node);

	if (!view->is_x11 && view->xdg_toplevel)
		wlr_xdg_toplevel_set_activated(view->xdg_toplevel, true);
#ifdef XWAYLAND
	else if (view->is_x11 && view->xwayland_surface)
		wlr_xwayland_surface_activate(view->xwayland_surface, true);
#endif

	struct wlr_surface *target = surface ? surface : view_get_wlr_surface(view);
	struct wlr_keyboard *kb = wlr_seat_get_keyboard(server->seat);
	if (target && kb) {
		wlr_seat_keyboard_notify_enter(server->seat, target,
			kb->keycodes, kb->num_keycodes, &kb->modifiers);
	}
	input_update_ime_focus(server, target);

	if (prev && prev != view)
		view_update_decorations(prev);
	view_update_decorations(view);
	view_update_foreign_toplevel(view);
}

void view_focus_next(struct elmira_server *server) {
	if (wl_list_empty(&server->views))
		return;
	struct elmira_view *v, *first = NULL, *second = NULL;
	wl_list_for_each(v, &server->views, link) {
		if (!v->mapped || v->is_minimized)
			continue;
		if (!first)
			first = v;
		else {
			second = v;
			break;
		}
	}
	struct elmira_view *pick = second ? second : first;
	if (pick)
		view_focus(pick, view_get_wlr_surface(pick));
}

void view_set_maximized(struct elmira_view *view, bool maximized) {
	if (!view || !view->mapped)
		return;
	struct elmira_output *out = view->output ? view->output : output_pick_active(view->server);
	if (!out)
		return;

	if (maximized && !view->is_maximized) {
		if (!view->is_fullscreen)
			view->saved_geom = view->geom;
		view->is_fullscreen = false;
		view->is_maximized = true;
		view_set_geometry(view, out->usable_area);
	} else if (!maximized && view->is_maximized) {
		view->is_maximized = false;
		struct wlr_box restore = view->saved_geom;
		if (restore.width <= 0 || restore.height <= 0)
			view_place_initial(view, 0, 0);
		else
			view_set_geometry(view, restore);
	}

	if (!view->is_x11 && view->xdg_toplevel) {
		wlr_xdg_toplevel_set_maximized(view->xdg_toplevel, view->is_maximized);
		wlr_xdg_toplevel_set_fullscreen(view->xdg_toplevel, view->is_fullscreen);
	}
#ifdef XWAYLAND
	else if (view->is_x11 && view->xwayland_surface) {
		wlr_xwayland_surface_set_maximized(view->xwayland_surface, view->is_maximized, view->is_maximized);
	}
#endif
	view_update_foreign_toplevel(view);
}

void view_set_fullscreen(struct elmira_view *view, bool fullscreen) {
	if (!view || !view->mapped)
		return;
	struct elmira_output *out = view->output ? view->output : output_pick_active(view->server);
	if (!out)
		return;

	if (fullscreen && !view->is_fullscreen) {
		if (!view->is_maximized)
			view->saved_geom = view->geom;
		view->is_maximized = false;
		view->is_fullscreen = true;
		wlr_scene_node_reparent(&view->scene_tree->node, view->server->layers[LYR_OVERLAY]);
		view_set_geometry(view, out->full_area);
	} else if (!fullscreen && view->is_fullscreen) {
		view->is_fullscreen = false;
		wlr_scene_node_reparent(&view->scene_tree->node,
			view->server->layers[view->is_floating ? LYR_FLOAT : LYR_TILE]);
		struct wlr_box restore = view->saved_geom;
		if (restore.width <= 0 || restore.height <= 0)
			view_place_initial(view, 0, 0);
		else
			view_set_geometry(view, restore);
	}

	if (!view->is_x11 && view->xdg_toplevel)
		wlr_xdg_toplevel_set_fullscreen(view->xdg_toplevel, view->is_fullscreen);
#ifdef XWAYLAND
	else if (view->is_x11 && view->xwayland_surface)
		wlr_xwayland_surface_set_fullscreen(view->xwayland_surface, view->is_fullscreen);
#endif
	view_update_foreign_toplevel(view);
}

void view_set_minimized(struct elmira_view *view, bool minimized) {
	if (!view || !view->mapped || view->is_minimized == minimized)
		return;
	view->is_minimized = minimized;
	wlr_scene_node_set_enabled(&view->scene_tree->node, !minimized);
#ifdef XWAYLAND
	if (view->is_x11 && view->xwayland_surface)
		wlr_xwayland_surface_set_minimized(view->xwayland_surface, minimized);
#endif
	if (minimized) {
		if (view->server->focused_view == view) {
			view->server->focused_view = NULL;
			view_focus_next(view->server);
		}
	} else {
		view_focus(view, view_get_wlr_surface(view));
	}
	view_update_foreign_toplevel(view);
}

void view_restore_minimized(struct elmira_server *server) {
	struct elmira_view *v;
	wl_list_for_each_reverse(v, &server->views, link) {
		if (v->mapped && v->is_minimized) {
			view_set_minimized(v, false);
			return;
		}
	}
}

void view_close(struct elmira_view *view) {
	if (!view)
		return;
	if (!view->is_x11 && view->xdg_toplevel)
		wlr_xdg_toplevel_send_close(view->xdg_toplevel);
#ifdef XWAYLAND
	else if (view->is_x11 && view->xwayland_surface)
		wlr_xwayland_surface_close(view->xwayland_surface);
#endif
}

void view_arrange_views(struct elmira_server *server) {
	if (!server->tiling_mode)
		return;
	struct elmira_output *out = output_pick_active(server);
	if (!out)
		return;

	int count = 0;
	struct elmira_view *v;
	wl_list_for_each(v, &server->views, link) {
		if (v->mapped && !v->is_minimized && !v->is_fullscreen && !v->is_floating)
			count++;
	}
	if (count == 0)
		return;

	struct wlr_box wa = out->usable_area;
	int g = g_config.gaps > 0 ? g_config.gaps : 0;
	int master_w = (count > 1) ? (wa.width - 3 * g) / 2 : (wa.width - 2 * g);
	int stack_w = wa.width - master_w - 3 * g;
	int idx = 0;
	wl_list_for_each(v, &server->views, link) {
		if (!v->mapped || v->is_minimized || v->is_fullscreen || v->is_floating)
			continue;
		struct wlr_box b;
		if (idx == 0) {
			b = (struct wlr_box){ wa.x + g, wa.y + g, master_w, wa.height - 2 * g };
		} else {
			int nstack = count - 1;
			int sh = (wa.height - (nstack + 1) * g) / nstack;
			b = (struct wlr_box){ wa.x + master_w + 2 * g, wa.y + g + (idx - 1) * (sh + g), stack_w, sh };
		}
		view_set_geometry(v, b);
		idx++;
	}
}

void view_begin_interactive(struct elmira_view *view, enum elmira_cursor_mode mode, uint32_t edges) {
	struct elmira_server *server = view->server;
	if (view->is_fullscreen)
		return;
	if (mode == CURSOR_MOVE && view->is_maximized)
		view_set_maximized(view, false);

	server->grabbed_view = view;
	server->cursor_mode = mode;
	server->grab_x = server->cursor->x;
	server->grab_y = server->cursor->y;
	server->grab_geobox = view->geom;
	server->resize_edges = edges;
	server->snap_state = SNAP_NONE;
}

/* Foreign Toplevel IPC */
static void on_ft_activate(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *v = wl_container_of(l, v, foreign_activate);
	if (v->is_minimized)
		view_set_minimized(v, false);
	view_focus(v, view_get_wlr_surface(v));
}

static void on_ft_close(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_view *v = wl_container_of(l, v, foreign_close);
	view_close(v);
}

static void on_ft_maximize(struct wl_listener *l, void *d) {
	struct elmira_view *v = wl_container_of(l, v, foreign_maximize);
	struct wlr_foreign_toplevel_handle_v1_maximized_event *ev = d;
	view_set_maximized(v, ev->maximized);
}

static void on_ft_fullscreen(struct wl_listener *l, void *d) {
	struct elmira_view *v = wl_container_of(l, v, foreign_fullscreen);
	struct wlr_foreign_toplevel_handle_v1_fullscreen_event *ev = d;
	view_set_fullscreen(v, ev->fullscreen);
}

static void on_ft_minimize(struct wl_listener *l, void *d) {
	struct elmira_view *v = wl_container_of(l, v, foreign_minimize);
	struct wlr_foreign_toplevel_handle_v1_minimized_event *ev = d;
	view_set_minimized(v, ev->minimized);
}

void view_create_foreign_toplevel(struct elmira_view *view) {
	if (view->foreign_toplevel)
		return;
	view->foreign_toplevel = wlr_foreign_toplevel_handle_v1_create(view->server->foreign_toplevel_mgr);
	if (!view->foreign_toplevel)
		return;
	view->foreign_activate.notify = on_ft_activate;
	wl_signal_add(&view->foreign_toplevel->events.request_activate, &view->foreign_activate);
	view->foreign_close.notify = on_ft_close;
	wl_signal_add(&view->foreign_toplevel->events.request_close, &view->foreign_close);
	view->foreign_maximize.notify = on_ft_maximize;
	wl_signal_add(&view->foreign_toplevel->events.request_maximize, &view->foreign_maximize);
	view->foreign_fullscreen.notify = on_ft_fullscreen;
	wl_signal_add(&view->foreign_toplevel->events.request_fullscreen, &view->foreign_fullscreen);
	view->foreign_minimize.notify = on_ft_minimize;
	wl_signal_add(&view->foreign_toplevel->events.request_minimize, &view->foreign_minimize);
	if (view->output)
		wlr_foreign_toplevel_handle_v1_output_enter(view->foreign_toplevel, view->output->wlr_output);
	view_update_foreign_toplevel(view);
}

void view_update_foreign_toplevel(struct elmira_view *view) {
	if (!view || !view->foreign_toplevel)
		return;
	wlr_foreign_toplevel_handle_v1_set_title(view->foreign_toplevel, view_get_title(view));
	wlr_foreign_toplevel_handle_v1_set_app_id(view->foreign_toplevel, view_get_app_id(view));
	wlr_foreign_toplevel_handle_v1_set_maximized(view->foreign_toplevel, view->is_maximized);
	wlr_foreign_toplevel_handle_v1_set_fullscreen(view->foreign_toplevel, view->is_fullscreen);
	wlr_foreign_toplevel_handle_v1_set_minimized(view->foreign_toplevel, view->is_minimized);
	wlr_foreign_toplevel_handle_v1_set_activated(view->foreign_toplevel, view == view->server->focused_view);
}

void view_destroy_foreign_toplevel(struct elmira_view *view) {
	if (!view || !view->foreign_toplevel)
		return;
	wl_list_remove(&view->foreign_activate.link);
	wl_list_remove(&view->foreign_close.link);
	wl_list_remove(&view->foreign_maximize.link);
	wl_list_remove(&view->foreign_fullscreen.link);
	wl_list_remove(&view->foreign_minimize.link);
	wlr_foreign_toplevel_handle_v1_destroy(view->foreign_toplevel);
	view->foreign_toplevel = NULL;
}

/* XDG Shell Handlers */
static void on_xdg_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, map);
	view->mapped = true;
	view->is_floating = true;

	struct wlr_box geo = view->xdg_toplevel->base->geometry;
	view_place_initial(view, geo.width, geo.height);
	if (view->xdg_toplevel->requested.fullscreen)
		view_set_fullscreen(view, true);
	else if (view->xdg_toplevel->requested.maximized)
		view_set_maximized(view, true);

	view_create_foreign_toplevel(view);
	view_focus(view, view->xdg_toplevel->base->surface);
}

static void on_xdg_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, unmap);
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
}

static void on_xdg_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, commit);
	if (view->xdg_toplevel->base->initial_commit) {
		wlr_xdg_toplevel_set_wm_capabilities(view->xdg_toplevel,
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE |
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN |
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE);
		wlr_xdg_toplevel_set_size(view->xdg_toplevel, 0, 0);
	} else if (view->mapped && view->surface_tree) {
		struct wlr_box g = view->xdg_toplevel->base->geometry;
		wlr_scene_node_set_position(&view->surface_tree->node, -g.x, -g.y);
	}
}

static void on_xdg_req_move(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, request_move);
	view_begin_interactive(view, CURSOR_MOVE, 0);
}

static void on_xdg_req_resize(struct wl_listener *listener, void *data) {
	struct elmira_view *view = wl_container_of(listener, view, request_resize);
	struct wlr_xdg_toplevel_resize_event *ev = data;
	view_begin_interactive(view, CURSOR_RESIZE, ev->edges);
}

static void on_xdg_req_maximize(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, request_maximize);
	if (view->xdg_toplevel->base->initialized)
		view_set_maximized(view, view->xdg_toplevel->requested.maximized);
}

static void on_xdg_req_fullscreen(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, request_fullscreen);
	if (view->xdg_toplevel->base->initialized)
		view_set_fullscreen(view, view->xdg_toplevel->requested.fullscreen);
}

static void on_xdg_req_minimize(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, request_minimize);
	view_set_minimized(view, true);
}

static void on_xdg_meta_change(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, set_title);
	view_update_foreign_toplevel(view);
}

static void on_xdg_appid_change(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, set_app_id);
	view_update_foreign_toplevel(view);
}

static void on_xdg_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, destroy);
	wl_list_remove(&view->map.link);
	wl_list_remove(&view->unmap.link);
	wl_list_remove(&view->commit.link);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->request_move.link);
	wl_list_remove(&view->request_resize.link);
	wl_list_remove(&view->request_maximize.link);
	wl_list_remove(&view->request_fullscreen.link);
	wl_list_remove(&view->request_minimize.link);
	wl_list_remove(&view->set_title.link);
	wl_list_remove(&view->set_app_id.link);
	view_destroy_foreign_toplevel(view);
	if (view->decoration) {
		wl_list_remove(&view->new_decoration_destroy.link);
		wl_list_remove(&view->decoration_request_mode.link);
	}
	wlr_scene_node_destroy(&view->scene_tree->node);
	wl_list_remove(&view->link);
	free(view);
}

static void on_new_xdg_toplevel(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, new_xdg_toplevel);
	struct wlr_xdg_toplevel *toplevel = data;

	struct elmira_view *view = elmira_calloc(1, sizeof(*view));
	view->server = server;
	view->is_x11 = false;
	view->is_floating = true;
	view->xdg_toplevel = toplevel;
	view->scene_tree = wlr_scene_tree_create(server->layers[LYR_FLOAT]);
	view->surface_tree = wlr_scene_xdg_surface_create(view->scene_tree, toplevel->base);
	view->scene_tree->node.data = view;
	toplevel->base->data = view->surface_tree;

	view->map.notify = on_xdg_map;
	wl_signal_add(&toplevel->base->surface->events.map, &view->map);
	view->unmap.notify = on_xdg_unmap;
	wl_signal_add(&toplevel->base->surface->events.unmap, &view->unmap);
	view->commit.notify = on_xdg_commit;
	wl_signal_add(&toplevel->base->surface->events.commit, &view->commit);
	view->destroy.notify = on_xdg_destroy;
	wl_signal_add(&toplevel->events.destroy, &view->destroy);

	view->request_move.notify = on_xdg_req_move;
	wl_signal_add(&toplevel->events.request_move, &view->request_move);
	view->request_resize.notify = on_xdg_req_resize;
	wl_signal_add(&toplevel->events.request_resize, &view->request_resize);
	view->request_maximize.notify = on_xdg_req_maximize;
	wl_signal_add(&toplevel->events.request_maximize, &view->request_maximize);
	view->request_fullscreen.notify = on_xdg_req_fullscreen;
	wl_signal_add(&toplevel->events.request_fullscreen, &view->request_fullscreen);
	view->request_minimize.notify = on_xdg_req_minimize;
	wl_signal_add(&toplevel->events.request_minimize, &view->request_minimize);
	view->set_title.notify = on_xdg_meta_change;
	wl_signal_add(&toplevel->events.set_title, &view->set_title);
	view->set_app_id.notify = on_xdg_appid_change;
	wl_signal_add(&toplevel->events.set_app_id, &view->set_app_id);

	wl_list_insert(&server->views, &view->link);
}

struct popup_commit_data {
	struct wlr_xdg_popup *popup;
	struct elmira_server *server;
	struct wl_listener commit;
	struct wl_listener destroy;
};

static void on_popup_commit(struct wl_listener *l, void *d) {
	(void)d;
	struct popup_commit_data *pd = wl_container_of(l, pd, commit);
	if (pd->popup->base->initial_commit) {
		struct elmira_output *out = output_pick_active(pd->server);
		if (out) {
			struct wlr_box box = out->full_area;
			struct wlr_scene_tree *ptree = pd->popup->base->data;
			if (ptree && ptree->node.parent) {
				int lx = 0, ly = 0;
				wlr_scene_node_coords(&ptree->node.parent->node, &lx, &ly);
				box.x -= lx;
				box.y -= ly;
			}
			wlr_xdg_popup_unconstrain_from_box(pd->popup, &box);
		}
	}
}

static void on_popup_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct popup_commit_data *pd = wl_container_of(l, pd, destroy);
	wl_list_remove(&pd->commit.link);
	wl_list_remove(&pd->destroy.link);
	free(pd);
}

struct wlr_scene_tree *view_popup_parent_tree(struct elmira_server *server, struct wlr_surface *parent) {
	if (!parent)
		return server->layers[LYR_TOP];
	struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(parent);
	if (xdg && xdg->data)
		return xdg->data;
	struct wlr_layer_surface_v1 *ls = wlr_layer_surface_v1_try_from_wlr_surface(parent);
	if (ls && ls->data) {
		struct elmira_layer_surface *els = ls->data;
		return els->scene_layer->tree;
	}
	return server->layers[LYR_TOP];
}

static void on_new_xdg_popup(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, new_xdg_popup);
	struct wlr_xdg_popup *popup = data;
	struct wlr_scene_tree *parent_tree = view_popup_parent_tree(server, popup->parent);
	popup->base->data = wlr_scene_xdg_surface_create(parent_tree, popup->base);

	struct popup_commit_data *pd = elmira_calloc(1, sizeof(*pd));
	pd->popup = popup;
	pd->server = server;
	pd->commit.notify = on_popup_commit;
	wl_signal_add(&popup->base->surface->events.commit, &pd->commit);
	pd->destroy.notify = on_popup_destroy;
	wl_signal_add(&popup->events.destroy, &pd->destroy);
}

static void on_decoration_request_mode(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, decoration_request_mode);
	enum wlr_xdg_toplevel_decoration_v1_mode mode = WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
	view->client_csd_only = (view->decoration->requested_mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
	if (view->client_csd_only)
		mode = WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
	if (view->xdg_toplevel->base->initialized)
		wlr_xdg_toplevel_decoration_v1_set_mode(view->decoration, mode);
	view_update_decorations(view);
}

static void on_decoration_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_view *view = wl_container_of(listener, view, new_decoration_destroy);
	wl_list_remove(&view->new_decoration_destroy.link);
	wl_list_remove(&view->decoration_request_mode.link);
	view->decoration = NULL;
}

static struct elmira_view *view_from_xdg_toplevel(struct elmira_server *server, struct wlr_xdg_toplevel *top) {
	struct elmira_view *v;
	wl_list_for_each(v, &server->views, link) {
		if (!v->is_x11 && v->xdg_toplevel == top)
			return v;
	}
	return NULL;
}

static void on_new_decoration(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, new_toplevel_decoration);
	struct wlr_xdg_toplevel_decoration_v1 *deco = data;
	struct elmira_view *view = view_from_xdg_toplevel(server, deco->toplevel);
	if (!view)
		return;
	view->decoration = deco;
	view->decoration_request_mode.notify = on_decoration_request_mode;
	wl_signal_add(&deco->events.request_mode, &view->decoration_request_mode);
	view->new_decoration_destroy.notify = on_decoration_destroy;
	wl_signal_add(&deco->events.destroy, &view->new_decoration_destroy);
	on_decoration_request_mode(&view->decoration_request_mode, deco);
}

static void on_xdg_activate(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, xdg_activation_request);
	struct wlr_xdg_activation_v1_request_activate_event *ev = data;
	struct wlr_xdg_toplevel *top = wlr_xdg_toplevel_try_from_wlr_surface(ev->surface);
	if (!top)
		return;
	struct elmira_view *v = view_from_xdg_toplevel(server, top);
	if (v && v->mapped) {
		if (v->is_minimized)
			view_set_minimized(v, false);
		view_focus(v, ev->surface);
	}
}

void view_subsystem_init(struct elmira_server *server) {
	server->xdg_shell = wlr_xdg_shell_create(server->display, 6);
	server->new_xdg_toplevel.notify = on_new_xdg_toplevel;
	wl_signal_add(&server->xdg_shell->events.new_toplevel, &server->new_xdg_toplevel);
	server->new_xdg_popup.notify = on_new_xdg_popup;
	wl_signal_add(&server->xdg_shell->events.new_popup, &server->new_xdg_popup);

	server->xdg_decoration_mgr = wlr_xdg_decoration_manager_v1_create(server->display);
	server->new_toplevel_decoration.notify = on_new_decoration;
	wl_signal_add(&server->xdg_decoration_mgr->events.new_toplevel_decoration,
		&server->new_toplevel_decoration);

	server->foreign_toplevel_mgr = wlr_foreign_toplevel_manager_v1_create(server->display);

	struct wlr_xdg_activation_v1 *activation = wlr_xdg_activation_v1_create(server->display);
	server->xdg_activation_request.notify = on_xdg_activate;
	wl_signal_add(&activation->events.request_activate, &server->xdg_activation_request);
}

void view_subsystem_finish(struct elmira_server *server) {
	wl_list_remove(&server->new_xdg_toplevel.link);
	wl_list_remove(&server->new_xdg_popup.link);
	wl_list_remove(&server->new_toplevel_decoration.link);
	wl_list_remove(&server->xdg_activation_request.link);
}
