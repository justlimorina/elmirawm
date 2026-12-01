// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <stdlib.h>
#include <time.h>
#include "log.h"
#include "server.h"
#include "util.h"

static enum elmira_layer layer_from_wlr(enum zwlr_layer_shell_v1_layer layer) {
	switch (layer) {
	case ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND: return LYR_BG;
	case ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM:     return LYR_BOTTOM;
	case ZWLR_LAYER_SHELL_V1_LAYER_TOP:        return LYR_TOP;
	case ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY:    return LYR_OVERLAY;
	}
	return LYR_TOP;
}

static void on_output_frame(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_output *out = wl_container_of(listener, out, frame);
	struct timespec now;
	if (!wlr_scene_output_commit(out->scene_output, NULL))
		return;
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(out->scene_output, &now);
}

static void on_output_request_state(struct wl_listener *listener, void *data) {
	struct elmira_output *out = wl_container_of(listener, out, request_state);
	const struct wlr_output_event_request_state *ev = data;
	wlr_output_commit_state(out->wlr_output, ev->state);
	output_arrange_layers(out);
	output_update_manager_config(out->server);
}

static void rescue_views_from_output(struct elmira_server *server, struct elmira_output *gone) {
	struct elmira_output *fallback = output_pick_active(server);
	struct elmira_view *view;
	wl_list_for_each(view, &server->views, link) {
		if (view->output != gone)
			continue;
		view->output = fallback;
		if (!fallback || !view->mapped)
			continue;
		if (view->is_fullscreen) {
			view_set_geometry(view, fallback->full_area);
		} else if (view->is_maximized) {
			view_set_geometry(view, fallback->usable_area);
		} else {
			struct wlr_box box = view->geom;
			int avail_w = fallback->usable_area.width;
			int avail_h = fallback->usable_area.height;
			if (box.width > avail_w) box.width = avail_w;
			if (box.height > avail_h) box.height = avail_h;
			box.x = fallback->usable_area.x + (avail_w - box.width) / 2;
			box.y = fallback->usable_area.y + (avail_h - box.height) / 2;
			view_set_geometry(view, box);
		}
		if (view->foreign_toplevel) {
			wlr_foreign_toplevel_handle_v1_output_leave(view->foreign_toplevel, gone->wlr_output);
			wlr_foreign_toplevel_handle_v1_output_enter(view->foreign_toplevel, fallback->wlr_output);
		}
	}
}

static void on_output_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_output *out = wl_container_of(listener, out, destroy);
	struct elmira_server *server = out->server;

	wl_list_remove(&out->frame.link);
	wl_list_remove(&out->request_state.link);
	wl_list_remove(&out->destroy.link);
	wl_list_remove(&out->link);

	struct elmira_layer_surface *ls, *tmp;
	wl_list_for_each_safe(ls, tmp, &server->layer_surfaces, link) {
		if (ls->output == out) {
			ls->output = NULL;
			wlr_layer_surface_v1_destroy(ls->layer_surface);
		}
	}

	if (!server->shutting_down) {
		rescue_views_from_output(server, out);
		output_update_manager_config(server);
	}
	out->wlr_output->data = NULL;
	free(out);
}

static void on_new_output(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, new_output);
	struct wlr_output *wlr_output = data;

	if (!wlr_output_init_render(wlr_output, server->allocator, server->renderer)) {
		elmira_log(ELMIRA_LOG_ERROR, "output %s init_render failed", wlr_output->name);
		return;
	}

	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);
	struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr_output);
	if (mode)
		wlr_output_state_set_mode(&state, mode);
	wlr_output_commit_state(wlr_output, &state);
	wlr_output_state_finish(&state);

	struct elmira_output *out = elmira_calloc(1, sizeof(*out));
	out->server = server;
	out->wlr_output = wlr_output;
	wlr_output->data = out;

	out->frame.notify = on_output_frame;
	wl_signal_add(&wlr_output->events.frame, &out->frame);
	out->request_state.notify = on_output_request_state;
	wl_signal_add(&wlr_output->events.request_state, &out->request_state);
	out->destroy.notify = on_output_destroy;
	wl_signal_add(&wlr_output->events.destroy, &out->destroy);

	wl_list_insert(&server->outputs, &out->link);

	struct wlr_output_layout_output *lo = wlr_output_layout_add_auto(server->output_layout, wlr_output);
	out->scene_output = wlr_scene_output_create(server->scene, wlr_output);
	wlr_scene_output_layout_add_output(server->scene_layout, lo, out->scene_output);

	output_arrange_layers(out);
	output_update_manager_config(server);
	elmira_log(ELMIRA_LOG_INFO, "output added: %s (%dx%d)",
		wlr_output->name, wlr_output->width, wlr_output->height);
}

static void on_layout_change(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_server *server = wl_container_of(listener, server, output_layout_change);
	struct elmira_output *out;
	wl_list_for_each(out, &server->outputs, link)
		output_arrange_layers(out);
	output_update_manager_config(server);
}

static void arrange_layer_pass(struct elmira_output *out, enum zwlr_layer_shell_v1_layer target,
		bool exclusive, struct wlr_box *usable) {
	struct elmira_layer_surface *ls;
	wl_list_for_each(ls, &out->server->layer_surfaces, link) {
		if (ls->output != out || ls->layer_surface->current.layer != target)
			continue;
		bool is_excl = ls->layer_surface->current.exclusive_zone > 0;
		if (is_excl != exclusive)
			continue;
		wlr_scene_layer_surface_v1_configure(ls->scene_layer, &out->full_area, usable);
	}
}

void output_arrange_layers(struct elmira_output *out) {
	if (!out)
		return;
	wlr_output_layout_get_box(out->server->output_layout, out->wlr_output, &out->full_area);
	out->usable_area = out->full_area;

	static const enum zwlr_layer_shell_v1_layer order[4] = {
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
		ZWLR_LAYER_SHELL_V1_LAYER_TOP,
		ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM,
		ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
	};
	for (int i = 0; i < 4; i++)
		arrange_layer_pass(out, order[i], true, &out->usable_area);
	for (int i = 0; i < 4; i++)
		arrange_layer_pass(out, order[i], false, &out->usable_area);
}

static void on_layer_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_layer_surface *ls = wl_container_of(listener, ls, map);
	output_arrange_layers(ls->output);
	if (ls->layer_surface->current.keyboard_interactive ==
			ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
		struct wlr_keyboard *kb = wlr_seat_get_keyboard(ls->server->seat);
		if (kb) {
			wlr_seat_keyboard_notify_enter(ls->server->seat, ls->layer_surface->surface,
				kb->keycodes, kb->num_keycodes, &kb->modifiers);
		}
		input_update_ime_focus(ls->server, ls->layer_surface->surface);
	}
}

static void on_layer_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_layer_surface *ls = wl_container_of(listener, ls, unmap);
	output_arrange_layers(ls->output);
	if (ls->server->focused_view)
		view_focus(ls->server->focused_view, view_get_wlr_surface(ls->server->focused_view));
}

static void on_layer_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_layer_surface *ls = wl_container_of(listener, ls, commit);
	if (!ls->layer_surface->initialized)
		return;
	if (ls->layer_surface->current.committed & WLR_LAYER_SURFACE_V1_STATE_LAYER) {
		enum elmira_layer idx = layer_from_wlr(ls->layer_surface->current.layer);
		wlr_scene_node_reparent(&ls->scene_layer->tree->node, ls->server->layers[idx]);
	}
	if (ls->layer_surface->initial_commit || ls->layer_surface->current.committed != 0)
		output_arrange_layers(ls->output);
}

static void on_layer_popup(struct wl_listener *listener, void *data) {
	struct elmira_layer_surface *ls = wl_container_of(listener, ls, new_popup);
	struct wlr_xdg_popup *popup = data;
	struct wlr_scene_tree *tree = wlr_scene_xdg_surface_create(ls->scene_layer->tree, popup->base);
	popup->base->data = tree;
	if (ls->output) {
		struct wlr_box box = ls->output->full_area;
		box.x -= ls->scene_layer->tree->node.x;
		box.y -= ls->scene_layer->tree->node.y;
		wlr_xdg_popup_unconstrain_from_box(popup, &box);
	}
}

static void on_layer_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct elmira_layer_surface *ls = wl_container_of(listener, ls, destroy);
	wl_list_remove(&ls->map.link);
	wl_list_remove(&ls->unmap.link);
	wl_list_remove(&ls->commit.link);
	wl_list_remove(&ls->destroy.link);
	wl_list_remove(&ls->new_popup.link);
	wl_list_remove(&ls->link);
	output_arrange_layers(ls->output);
	free(ls);
}

static void on_new_layer_surface(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, new_layer_surface);
	struct wlr_layer_surface_v1 *layer_surface = data;

	if (!layer_surface->output) {
		struct elmira_output *active = output_pick_active(server);
		if (!active) {
			wlr_layer_surface_v1_destroy(layer_surface);
			return;
		}
		layer_surface->output = active->wlr_output;
	}

	struct elmira_output *out = layer_surface->output->data;
	struct elmira_layer_surface *ls = elmira_calloc(1, sizeof(*ls));
	ls->server = server;
	ls->output = out;
	ls->layer_surface = layer_surface;
	ls->scene_layer = wlr_scene_layer_surface_v1_create(
		server->layers[layer_from_wlr(layer_surface->pending.layer)], layer_surface);
	layer_surface->data = ls;

	ls->map.notify = on_layer_map;
	wl_signal_add(&layer_surface->surface->events.map, &ls->map);
	ls->unmap.notify = on_layer_unmap;
	wl_signal_add(&layer_surface->surface->events.unmap, &ls->unmap);
	ls->commit.notify = on_layer_commit;
	wl_signal_add(&layer_surface->surface->events.commit, &ls->commit);
	ls->destroy.notify = on_layer_destroy;
	wl_signal_add(&layer_surface->events.destroy, &ls->destroy);
	ls->new_popup.notify = on_layer_popup;
	wl_signal_add(&layer_surface->events.new_popup, &ls->new_popup);

	wl_list_insert(&server->layer_surfaces, &ls->link);
	output_arrange_layers(out);
}

static void handle_output_mgr_cfg(struct elmira_server *server,
		struct wlr_output_configuration_v1 *cfg, bool apply) {
	bool ok = true;
	struct wlr_output_configuration_head_v1 *head;

	wl_list_for_each(head, &cfg->heads, link) {
		struct wlr_output_state st;
		wlr_output_state_init(&st);
		wlr_output_head_v1_state_apply(&head->state, &st);
		if (apply) {
			if (!wlr_output_commit_state(head->state.output, &st))
				ok = false;
			else if (head->state.enabled)
				wlr_output_layout_add(server->output_layout, head->state.output,
					head->state.x, head->state.y);
		} else if (!wlr_output_test_state(head->state.output, &st)) {
			ok = false;
		}
		wlr_output_state_finish(&st);
	}

	if (ok)
		wlr_output_configuration_v1_send_succeeded(cfg);
	else
		wlr_output_configuration_v1_send_failed(cfg);
	wlr_output_configuration_v1_destroy(cfg);

	if (apply) {
		struct elmira_output *out;
		wl_list_for_each(out, &server->outputs, link)
			output_arrange_layers(out);
		output_update_manager_config(server);
	}
}

static void on_output_mgr_apply(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, output_mgr_apply);
	handle_output_mgr_cfg(server, data, true);
}

static void on_output_mgr_test(struct wl_listener *listener, void *data) {
	struct elmira_server *server = wl_container_of(listener, server, output_mgr_test);
	handle_output_mgr_cfg(server, data, false);
}

static void on_power_set_mode(struct wl_listener *listener, void *data) {
	(void)listener;
	struct wlr_output_power_v1_set_mode_event *ev = data;
	struct wlr_output_state st;
	wlr_output_state_init(&st);
	wlr_output_state_set_enabled(&st, ev->mode == ZWLR_OUTPUT_POWER_V1_MODE_ON);
	wlr_output_commit_state(ev->output, &st);
	wlr_output_state_finish(&st);
}

void output_update_manager_config(struct elmira_server *server) {
	struct wlr_output_configuration_v1 *cfg = wlr_output_configuration_v1_create();
	if (!cfg)
		return;
	struct elmira_output *out;
	wl_list_for_each(out, &server->outputs, link) {
		struct wlr_output_configuration_head_v1 *head =
			wlr_output_configuration_head_v1_create(cfg, out->wlr_output);
		if (head) {
			struct wlr_box box;
			wlr_output_layout_get_box(server->output_layout, out->wlr_output, &box);
			head->state.x = box.x;
			head->state.y = box.y;
		}
	}
	wlr_output_manager_v1_set_configuration(server->output_mgr, cfg);
}

struct elmira_output *output_at_point(struct elmira_server *server, double lx, double ly) {
	struct wlr_output *wout = wlr_output_layout_output_at(server->output_layout, lx, ly);
	return wout ? wout->data : NULL;
}

struct elmira_output *output_pick_active(struct elmira_server *server) {
	if (server->cursor) {
		struct elmira_output *cur_out = output_at_point(server, server->cursor->x, server->cursor->y);
		if (cur_out)
			return cur_out;
	}
	if (!wl_list_empty(&server->outputs)) {
		struct elmira_output *first;
		first = wl_container_of(server->outputs.next, first, link);
		return first;
	}
	return NULL;
}

double output_scale_for_box(struct elmira_server *server, const struct wlr_box *box) {
	double cx = box ? box->x + box->width / 2.0 : 0.0;
	double cy = box ? box->y + box->height / 2.0 : 0.0;
	struct elmira_output *out = output_at_point(server, cx, cy);
	if (!out)
		out = output_pick_active(server);
	return (out && out->wlr_output->scale > 0.0f) ? (double)out->wlr_output->scale : 1.0;
}

void output_subsystem_init(struct elmira_server *server) {
	server->output_layout = wlr_output_layout_create(server->display);
	server->scene_layout = wlr_scene_attach_output_layout(server->scene, server->output_layout);

	server->new_output.notify = on_new_output;
	wl_signal_add(&server->backend->events.new_output, &server->new_output);
	server->output_layout_change.notify = on_layout_change;
	wl_signal_add(&server->output_layout->events.change, &server->output_layout_change);

	server->output_mgr = wlr_output_manager_v1_create(server->display);
	server->output_mgr_apply.notify = on_output_mgr_apply;
	wl_signal_add(&server->output_mgr->events.apply, &server->output_mgr_apply);
	server->output_mgr_test.notify = on_output_mgr_test;
	wl_signal_add(&server->output_mgr->events.test, &server->output_mgr_test);

	server->output_power_mgr = wlr_output_power_manager_v1_create(server->display);
	server->output_power_set_mode.notify = on_power_set_mode;
	wl_signal_add(&server->output_power_mgr->events.set_mode, &server->output_power_set_mode);

	server->layer_shell = wlr_layer_shell_v1_create(server->display, 4);
	server->new_layer_surface.notify = on_new_layer_surface;
	wl_signal_add(&server->layer_shell->events.new_surface, &server->new_layer_surface);
}

void output_subsystem_finish(struct elmira_server *server) {
	wl_list_remove(&server->new_output.link);
	wl_list_remove(&server->output_layout_change.link);
	wl_list_remove(&server->output_mgr_apply.link);
	wl_list_remove(&server->output_mgr_test.link);
	wl_list_remove(&server->output_power_set_mode.link);
	wl_list_remove(&server->new_layer_surface.link);
}
