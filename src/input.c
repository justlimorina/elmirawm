// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <libinput.h>
#include <linux/input-event-codes.h>
#include <stdlib.h>
#include <string.h>
#include <wlr/backend/libinput.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/util/edges.h>
#include <xkbcommon/xkbcommon.h>
#include "config_loader.h"
#include "log.h"
#include "render_menu.h"
#include "server.h"
#include "util.h"

struct elmira_pointer_device {
	struct wl_list link;
	struct elmira_server *server;
	struct wlr_input_device *device;
	struct wl_listener destroy;
};

static struct wl_list g_pointer_devs;
static bool g_pointer_devs_inited = false;

static void apply_libinput_prefs(struct wlr_input_device *dev) {
	if (!wlr_input_device_is_libinput(dev))
		return;
	struct libinput_device *ldev = wlr_libinput_get_device_handle(dev);
	if (!ldev)
		return;
	if (libinput_device_config_scroll_has_natural_scroll(ldev))
		libinput_device_config_scroll_set_natural_scroll_enabled(ldev, g_config.natural_scroll ? 1 : 0);
	if (libinput_device_config_tap_get_finger_count(ldev) > 0)
		libinput_device_config_tap_set_enabled(ldev, LIBINPUT_CONFIG_TAP_ENABLED);
}

void input_reapply_pointer_config(struct elmira_server *server) {
	(void)server;
	if (!g_pointer_devs_inited)
		return;
	struct elmira_pointer_device *pd;
	wl_list_for_each(pd, &g_pointer_devs, link)
		apply_libinput_prefs(pd->device);
}

static struct elmira_view *view_at_point(struct elmira_server *server, double lx, double ly,
		struct wlr_surface **out_surface, double *sx, double *sy) {
	struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node, lx, ly, sx, sy);
	if (!node || node->type != WLR_SCENE_NODE_BUFFER)
		return NULL;
	struct wlr_scene_buffer *sbuf = wlr_scene_buffer_from_node(node);
	struct wlr_scene_surface *ssurf = wlr_scene_surface_try_from_buffer(sbuf);
	if (!ssurf)
		return NULL;
	*out_surface = ssurf->surface;

	struct wlr_scene_tree *tree = node->parent;
	while (tree && !tree->node.data)
		tree = tree->node.parent;
	if (!tree)
		return NULL;
	return tree->node.data;
}

static struct wlr_surface *surface_at_point(struct elmira_server *server, double lx, double ly,
		double *sx, double *sy) {
	struct wlr_scene_node *node = wlr_scene_node_at(&server->scene->tree.node, lx, ly, sx, sy);
	if (!node || node->type != WLR_SCENE_NODE_BUFFER)
		return NULL;
	struct wlr_scene_buffer *sbuf = wlr_scene_buffer_from_node(node);
	struct wlr_scene_surface *ssurf = wlr_scene_surface_try_from_buffer(sbuf);
	return ssurf ? ssurf->surface : NULL;
}

/* Desktop MD3 Menu */
void input_hide_menu(struct elmira_server *server) {
	if (!server->menu_visible)
		return;
	server->menu_visible = false;
	server->menu_hover = -1;
	if (server->menu_buf)
		wlr_scene_node_set_enabled(&server->menu_buf->node, false);
}

static void menu_render_refresh(struct elmira_server *server, int hover) {
	double scale = output_scale_for_box(server, &server->menu_box);
	struct wlr_buffer *buf = render_menu_buffer(hover, scale);
	if (!buf)
		return;
	if (!server->menu_buf)
		server->menu_buf = wlr_scene_buffer_create(server->layers[LYR_MENU], NULL);
	wlr_scene_buffer_set_buffer(server->menu_buf, buf);
	wlr_scene_buffer_set_dest_size(server->menu_buf, server->menu_box.width, server->menu_box.height);
	wlr_scene_node_set_position(&server->menu_buf->node, server->menu_box.x, server->menu_box.y);
	wlr_scene_node_set_enabled(&server->menu_buf->node, true);
	wlr_buffer_drop(buf);
}

static void menu_show_at(struct elmira_server *server, int x, int y) {
	struct elmira_output *out = output_at_point(server, x, y);
	if (!out)
		out = output_pick_active(server);
	if (!out)
		return;
	int w = MENU_WIDTH;
	int h = get_menu_height();
	struct wlr_box wa = out->usable_area;
	if (x + w > wa.x + wa.width) x = wa.x + wa.width - w - 4;
	if (y + h > wa.y + wa.height) y = wa.y + wa.height - h - 4;
	if (x < wa.x) x = wa.x + 4;
	if (y < wa.y) y = wa.y + 4;

	server->menu_box = (struct wlr_box){ x, y, w, h };
	server->menu_hover = -1;
	server->menu_visible = true;
	menu_render_refresh(server, -1);
}

static void menu_handle_motion(struct elmira_server *server) {
	int rx = (int)server->cursor->x - server->menu_box.x;
	int ry = (int)server->cursor->y - server->menu_box.y;
	int idx = get_menu_item_at(rx, ry);
	if (idx != server->menu_hover) {
		server->menu_hover = idx;
		menu_render_refresh(server, idx);
	}
}

static void menu_handle_click(struct elmira_server *server) {
	int rx = (int)server->cursor->x - server->menu_box.x;
	int ry = (int)server->cursor->y - server->menu_box.y;
	int idx = get_menu_item_at(rx, ry);
	input_hide_menu(server);
	if (idx < 0 || idx >= g_config.menu_item_count)
		return;
	MenuItem *mi = &g_config.menu_items[idx];
	if (mi->action && strcmp(mi->action, "reload") == 0)
		server_reload_config(server);
	else if (mi->action && strcmp(mi->action, "quit") == 0)
		wl_display_terminate(server->display);
	else if (mi->cmd && mi->cmd[0])
		elmira_spawn_cmd(mi->cmd);
}

/* Snapping */
enum elmira_snap input_detect_snap(double cx, double cy, struct elmira_output *out) {
	if (!out)
		return SNAP_NONE;
	const int edge = 16;
	struct wlr_box wa = out->usable_area;
	bool left = cx <= wa.x + edge;
	bool right = cx >= wa.x + wa.width - edge;
	bool top = cy <= wa.y + edge;
	bool bottom = cy >= wa.y + wa.height - edge;

	if (top && left) return SNAP_TOP_LEFT;
	if (top && right) return SNAP_TOP_RIGHT;
	if (bottom && left) return SNAP_BOTTOM_LEFT;
	if (bottom && right) return SNAP_BOTTOM_RIGHT;
	if (left) return SNAP_LEFT;
	if (right) return SNAP_RIGHT;
	if (top) return SNAP_MAXIMIZE;
	return SNAP_NONE;
}

struct wlr_box input_snap_geometry(enum elmira_snap snap, struct elmira_output *out, int gaps) {
	struct wlr_box wa = out->usable_area;
	int g = gaps > 0 ? gaps : 0;
	int hw = (wa.width - 3 * g) / 2;
	int hh = (wa.height - 3 * g) / 2;
	int fh = wa.height - 2 * g;

	switch (snap) {
	case SNAP_LEFT:         return (struct wlr_box){ wa.x + g, wa.y + g, hw, fh };
	case SNAP_RIGHT:        return (struct wlr_box){ wa.x + 2 * g + hw, wa.y + g, hw, fh };
	case SNAP_TOP_LEFT:     return (struct wlr_box){ wa.x + g, wa.y + g, hw, hh };
	case SNAP_TOP_RIGHT:    return (struct wlr_box){ wa.x + 2 * g + hw, wa.y + g, hw, hh };
	case SNAP_BOTTOM_LEFT:  return (struct wlr_box){ wa.x + g, wa.y + 2 * g + hh, hw, hh };
	case SNAP_BOTTOM_RIGHT: return (struct wlr_box){ wa.x + 2 * g + hw, wa.y + 2 * g + hh, hw, hh };
	case SNAP_MAXIMIZE:     return wa;
	case SNAP_NONE:
	default:                return wa;
	}
}

void input_update_snap_preview(struct elmira_server *server, enum elmira_snap snap, struct elmira_output *out) {
	if (snap == SNAP_NONE || !out) {
		server->snap_state = SNAP_NONE;
		wlr_scene_node_set_enabled(&server->snap_preview->node, false);
		return;
	}
	server->snap_state = snap;
	struct wlr_box box = input_snap_geometry(snap, out, g_config.gaps);
	wlr_scene_rect_set_size(server->snap_preview, box.width, box.height);
	wlr_scene_node_set_position(&server->snap_preview->node, box.x, box.y);
	wlr_scene_node_set_enabled(&server->snap_preview->node, true);
}

static void process_cursor_move(struct elmira_server *server) {
	struct elmira_view *view = server->grabbed_view;
	int nx = server->grab_geobox.x + (int)(server->cursor->x - server->grab_x);
	int ny = server->grab_geobox.y + (int)(server->cursor->y - server->grab_y);
	struct wlr_box box = { nx, ny, view->geom.width, view->geom.height };
	view_set_geometry(view, box);

	struct elmira_output *out = output_at_point(server, server->cursor->x, server->cursor->y);
	view->output = out ? out : view->output;
	enum elmira_snap snap = input_detect_snap(server->cursor->x, server->cursor->y, out);
	input_update_snap_preview(server, snap, out);
}

static void process_cursor_resize(struct elmira_server *server) {
	struct elmira_view *view = server->grabbed_view;
	double dx = server->cursor->x - server->grab_x;
	double dy = server->cursor->y - server->grab_y;
	struct wlr_box box = server->grab_geobox;

	if (server->resize_edges & WLR_EDGE_LEFT) {
		int nw = box.width - (int)dx;
		if (nw >= 120) { box.x += (int)dx; box.width = nw; }
	} else if (server->resize_edges & WLR_EDGE_RIGHT) {
		int nw = box.width + (int)dx;
		if (nw >= 120) box.width = nw;
	}
	if (server->resize_edges & WLR_EDGE_TOP) {
		int nh = box.height - (int)dy;
		if (nh >= 80) { box.y += (int)dy; box.height = nh; }
	} else if (server->resize_edges & WLR_EDGE_BOTTOM) {
		int nh = box.height + (int)dy;
		if (nh >= 80) box.height = nh;
	}
	view_set_geometry(view, box);
}

static void process_cursor_motion(struct elmira_server *server, uint32_t time_msec) {
	if (server->cursor_mode == CURSOR_MOVE && server->grabbed_view) {
		process_cursor_move(server);
		return;
	}
	if (server->cursor_mode == CURSOR_RESIZE && server->grabbed_view) {
		process_cursor_resize(server);
		return;
	}
	if (server->menu_visible) {
		menu_handle_motion(server);
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
		return;
	}

	double sx = 0, sy = 0;
	struct wlr_surface *surface = surface_at_point(server, server->cursor->x, server->cursor->y, &sx, &sy);
	if (!surface) {
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
		wlr_seat_pointer_notify_clear_focus(server->seat);
		return;
	}
	wlr_seat_pointer_notify_enter(server->seat, surface, sx, sy);
	wlr_seat_pointer_notify_motion(server->seat, time_msec, sx, sy);
}

static void on_cursor_motion(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, cursor_motion);
	struct wlr_pointer_motion_event *ev = d;
	wlr_cursor_move(server->cursor, &ev->pointer->base, ev->delta_x, ev->delta_y);
	wlr_relative_pointer_manager_v1_send_relative_motion(server->relative_pointer_mgr,
		server->seat, (uint64_t)ev->time_msec * 1000,
		ev->delta_x, ev->delta_y, ev->unaccel_dx, ev->unaccel_dy);
	process_cursor_motion(server, ev->time_msec);
}

static void on_cursor_motion_abs(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, cursor_motion_absolute);
	struct wlr_pointer_motion_absolute_event *ev = d;
	wlr_cursor_warp_absolute(server->cursor, &ev->pointer->base, ev->x, ev->y);
	process_cursor_motion(server, ev->time_msec);
}

static uint32_t nearest_edges_for_point(const struct wlr_box *box, double lx, double ly) {
	uint32_t edges = 0;
	edges |= (lx < box->x + box->width / 2.0) ? WLR_EDGE_LEFT : WLR_EDGE_RIGHT;
	edges |= (ly < box->y + box->height / 2.0) ? WLR_EDGE_TOP : WLR_EDGE_BOTTOM;
	return edges;
}

static void on_cursor_button(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, cursor_button);
	struct wlr_pointer_button_event *ev = d;
	server->super_tap_candidate = false;

	if (ev->state == WL_POINTER_BUTTON_STATE_RELEASED) {
		if (server->cursor_mode == CURSOR_MOVE && server->grabbed_view) {
			if (server->snap_state != SNAP_NONE) {
				struct elmira_output *out = output_at_point(server, server->cursor->x, server->cursor->y);
				if (out) {
					if (server->snap_state == SNAP_MAXIMIZE) {
						view_set_maximized(server->grabbed_view, true);
					} else {
						struct wlr_box sb = input_snap_geometry(server->snap_state, out, g_config.gaps);
						view_set_geometry(server->grabbed_view, sb);
					}
				}
			}
			input_update_snap_preview(server, SNAP_NONE, NULL);
		}
		server->cursor_mode = CURSOR_PASSTHROUGH;
		server->grabbed_view = NULL;
		wlr_seat_pointer_notify_button(server->seat, ev->time_msec, ev->button, ev->state);
		return;
	}

	if (server->menu_visible) {
		if (ev->button == BTN_LEFT)
			menu_handle_click(server);
		else
			input_hide_menu(server);
		return;
	}

	double sx = 0, sy = 0;
	struct wlr_surface *surface = NULL;
	struct elmira_view *view = view_at_point(server, server->cursor->x, server->cursor->y, &surface, &sx, &sy);
	struct wlr_keyboard *kb = wlr_seat_get_keyboard(server->seat);
	uint32_t mods = kb ? wlr_keyboard_get_modifiers(kb) : 0;

	if (view && (mods & WLR_MODIFIER_LOGO)) {
		view_focus(view, surface);
		if (ev->button == BTN_LEFT) {
			view_begin_interactive(view, CURSOR_MOVE, 0);
			return;
		}
		if (ev->button == BTN_RIGHT) {
			view_begin_interactive(view, CURSOR_RESIZE,
				nearest_edges_for_point(&view->geom, server->cursor->x, server->cursor->y));
			return;
		}
	}

	if (view) {
		view_focus(view, surface);
	} else {
		struct wlr_surface *ls_surf = surface_at_point(server, server->cursor->x, server->cursor->y, &sx, &sy);
		if (!ls_surf && ev->button == BTN_RIGHT) {
			menu_show_at(server, (int)server->cursor->x, (int)server->cursor->y);
			return;
		}
	}

	wlr_seat_pointer_notify_button(server->seat, ev->time_msec, ev->button, ev->state);
}

static void on_cursor_axis(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, cursor_axis);
	struct wlr_pointer_axis_event *ev = d;
	wlr_seat_pointer_notify_axis(server->seat, ev->time_msec, ev->orientation,
		ev->delta, ev->delta_discrete, ev->source, ev->relative_direction);
}

static void on_cursor_frame(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, cursor_frame);
	wlr_seat_pointer_notify_frame(server->seat);
}

static void on_request_set_cursor(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, request_set_cursor);
	struct wlr_seat_pointer_request_set_cursor_event *ev = d;
	if (server->seat->pointer_state.focused_client == ev->seat_client)
		wlr_cursor_set_surface(server->cursor, ev->surface, ev->hotspot_x, ev->hotspot_y);
}

static void on_request_set_shape(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, request_set_shape);
	struct wlr_cursor_shape_manager_v1_request_set_shape_event *ev = d;
	if (ev->device_type == WLR_CURSOR_SHAPE_MANAGER_V1_DEVICE_TYPE_POINTER &&
			server->seat->pointer_state.focused_client == ev->seat_client)
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, wlr_cursor_shape_v1_name(ev->shape));
}

/* Keybindings */
static bool is_super_sym(xkb_keysym_t sym) {
	return sym == XKB_KEY_Super_L || sym == XKB_KEY_Super_R;
}

static bool handle_compositor_keybind(struct elmira_server *server, uint32_t mods, xkb_keysym_t sym) {
	uint32_t clean_mods = mods & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);

	if (clean_mods == (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT) &&
			sym >= XKB_KEY_XF86Switch_VT_1 && sym <= XKB_KEY_XF86Switch_VT_12) {
		if (server->session)
			wlr_session_change_vt(server->session, (unsigned)(sym - XKB_KEY_XF86Switch_VT_1 + 1));
		return true;
	}

	if (clean_mods == WLR_MODIFIER_ALT && sym == XKB_KEY_Tab) {
		view_focus_next(server);
		return true;
	}

	if (clean_mods == WLR_MODIFIER_LOGO) {
		switch (sym) {
		case XKB_KEY_p:
			elmira_spawn_cmd(g_config.launcher);
			return true;
		case XKB_KEY_Tab:
			view_focus_next(server);
			return true;
		case XKB_KEY_w:
			if (server->focused_view)
				view_set_maximized(server->focused_view, !server->focused_view->is_maximized);
			return true;
		case XKB_KEY_e:
			if (server->focused_view)
				view_set_fullscreen(server->focused_view, !server->focused_view->is_fullscreen);
			return true;
		case XKB_KEY_minus:
			if (server->focused_view)
				view_set_minimized(server->focused_view, true);
			return true;
		case XKB_KEY_equal:
			view_restore_minimized(server);
			return true;
		}
	}

	if (clean_mods == (WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT)) {
		switch (sym) {
		case XKB_KEY_Return:
			elmira_spawn_cmd(g_config.terminal);
			return true;
		case XKB_KEY_R:
		case XKB_KEY_r:
			server_reload_config(server);
			return true;
		case XKB_KEY_C:
		case XKB_KEY_c:
			if (server->focused_view)
				view_close(server->focused_view);
			return true;
		case XKB_KEY_Q:
		case XKB_KEY_q:
			wl_display_terminate(server->display);
			return true;
		case XKB_KEY_space:
			server->tiling_mode = !server->tiling_mode;
			{
				struct elmira_view *v;
				wl_list_for_each(v, &server->views, link)
					v->is_floating = !server->tiling_mode;
				view_arrange_views(server);
			}
			return true;
		}
	}

	return false;
}

static void on_kbd_key(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, kbd_group_key);
	struct wlr_keyboard_key_event *ev = d;
	struct wlr_keyboard *kb = &server->keyboard_group->keyboard;
	uint32_t keycode = ev->keycode + 8;
	const xkb_keysym_t *syms = NULL;
	int nsyms = xkb_state_key_get_syms(kb->xkb_state, keycode, &syms);
	uint32_t mods = wlr_keyboard_get_modifiers(kb);
	bool handled = false;

	if (ev->state == WL_KEYBOARD_KEY_STATE_PRESSED) {
		bool only_super = false;
		for (int i = 0; i < nsyms; i++) {
			if (is_super_sym(syms[i]) && (mods & ~WLR_MODIFIER_LOGO) == 0)
				only_super = true;
			if (handle_compositor_keybind(server, mods, syms[i]))
				handled = true;
		}
		server->super_tap_candidate = only_super && !handled;
	} else if (ev->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
		for (int i = 0; i < nsyms; i++) {
			if (is_super_sym(syms[i]) && server->super_tap_candidate) {
				elmira_spawn_cmd(g_config.launcher);
				server->super_tap_candidate = false;
			}
		}
		if (nsyms > 0 && !is_super_sym(syms[0]))
			server->super_tap_candidate = false;
	}

	if (handled)
		return;

	if (server->ime_kbd_grab) {
		wlr_input_method_keyboard_grab_v2_set_keyboard(server->ime_kbd_grab, kb);
		wlr_input_method_keyboard_grab_v2_send_key(server->ime_kbd_grab,
			ev->time_msec, ev->keycode, ev->state);
		return;
	}

	wlr_seat_set_keyboard(server->seat, kb);
	wlr_seat_keyboard_notify_key(server->seat, ev->time_msec, ev->keycode, ev->state);
}

static void on_kbd_modifiers(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, kbd_group_modifiers);
	struct wlr_keyboard *kb = &server->keyboard_group->keyboard;
	if (server->ime_kbd_grab) {
		wlr_input_method_keyboard_grab_v2_set_keyboard(server->ime_kbd_grab, kb);
		wlr_input_method_keyboard_grab_v2_send_modifiers(server->ime_kbd_grab, &kb->modifiers);
		return;
	}
	wlr_seat_set_keyboard(server->seat, kb);
	wlr_seat_keyboard_notify_modifiers(server->seat, &kb->modifiers);
}

static void on_pointer_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_pointer_device *pd = wl_container_of(l, pd, destroy);
	wl_list_remove(&pd->destroy.link);
	wl_list_remove(&pd->link);
	free(pd);
}

static void attach_device(struct elmira_server *server, struct wlr_input_device *dev) {
	if (dev->type == WLR_INPUT_DEVICE_KEYBOARD) {
		struct wlr_keyboard *kb = wlr_keyboard_from_input_device(dev);
		struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
		struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
		if (km) {
			wlr_keyboard_set_keymap(kb, km);
			xkb_keymap_unref(km);
		}
		xkb_context_unref(ctx);
		wlr_keyboard_set_repeat_info(kb, 30, 300);
		wlr_keyboard_group_add_keyboard(server->keyboard_group, kb);
	} else if (dev->type == WLR_INPUT_DEVICE_POINTER) {
		apply_libinput_prefs(dev);
		wlr_cursor_attach_input_device(server->cursor, dev);
		struct elmira_pointer_device *pd = elmira_calloc(1, sizeof(*pd));
		pd->server = server;
		pd->device = dev;
		pd->destroy.notify = on_pointer_destroy;
		wl_signal_add(&dev->events.destroy, &pd->destroy);
		wl_list_insert(&g_pointer_devs, &pd->link);
	}

	uint32_t caps = WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD;
	wlr_seat_set_capabilities(server->seat, caps);
}

static void on_new_input(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, new_input);
	attach_device(server, d);
}

static void on_new_virtual_kbd(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, new_virtual_keyboard);
	struct wlr_virtual_keyboard_v1 *vkbd = d;
	attach_device(server, &vkbd->keyboard.base);
}

static void on_new_virtual_ptr(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, new_virtual_pointer);
	struct wlr_virtual_pointer_v1_new_pointer_event *ev = d;
	attach_device(server, &ev->new_pointer->pointer.base);
}

/* IME Relay: text-input-v3 <-> input-method-v2 */
static void sync_text_input_to_ime(struct elmira_server *server, struct elmira_text_input *eti) {
	if (!server->input_method || !eti)
		return;
	struct wlr_text_input_v3 *ti = eti->ti;
	if (ti->current.features & WLR_TEXT_INPUT_V3_FEATURE_SURROUNDING_TEXT) {
		wlr_input_method_v2_send_surrounding_text(server->input_method,
			ti->current.surrounding.text ? ti->current.surrounding.text : "",
			ti->current.surrounding.cursor, ti->current.surrounding.anchor);
	}
	wlr_input_method_v2_send_text_change_cause(server->input_method, ti->current.text_change_cause);
	if (ti->current.features & WLR_TEXT_INPUT_V3_FEATURE_CONTENT_TYPE) {
		wlr_input_method_v2_send_content_type(server->input_method,
			ti->current.content_type.hint, ti->current.content_type.purpose);
	}
	wlr_input_method_v2_send_done(server->input_method);
}

static void on_ti_enable(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_text_input *eti = wl_container_of(l, eti, enable);
	eti->server->active_text_input = eti;
	if (eti->server->input_method) {
		wlr_input_method_v2_send_activate(eti->server->input_method);
		sync_text_input_to_ime(eti->server, eti);
	}
}

static void on_ti_commit(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_text_input *eti = wl_container_of(l, eti, commit);
	if (eti->server->active_text_input == eti && eti->ti->current_enabled)
		sync_text_input_to_ime(eti->server, eti);
}

static void on_ti_disable(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_text_input *eti = wl_container_of(l, eti, disable);
	if (eti->server->active_text_input == eti) {
		eti->server->active_text_input = NULL;
		if (eti->server->input_method) {
			wlr_input_method_v2_send_deactivate(eti->server->input_method);
			wlr_input_method_v2_send_done(eti->server->input_method);
		}
	}
}

static void on_ti_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_text_input *eti = wl_container_of(l, eti, destroy);
	if (eti->server->active_text_input == eti)
		eti->server->active_text_input = NULL;
	wl_list_remove(&eti->enable.link);
	wl_list_remove(&eti->commit.link);
	wl_list_remove(&eti->disable.link);
	wl_list_remove(&eti->destroy.link);
	wl_list_remove(&eti->link);
	free(eti);
}

static void on_new_text_input(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, new_text_input);
	struct wlr_text_input_v3 *ti = d;
	struct elmira_text_input *eti = elmira_calloc(1, sizeof(*eti));
	eti->server = server;
	eti->ti = ti;
	eti->enable.notify = on_ti_enable;
	wl_signal_add(&ti->events.enable, &eti->enable);
	eti->commit.notify = on_ti_commit;
	wl_signal_add(&ti->events.commit, &eti->commit);
	eti->disable.notify = on_ti_disable;
	wl_signal_add(&ti->events.disable, &eti->disable);
	eti->destroy.notify = on_ti_destroy;
	wl_signal_add(&ti->events.destroy, &eti->destroy);
	wl_list_insert(&server->text_inputs, &eti->link);
}

static void on_ime_commit(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, ime_commit);
	struct wlr_input_method_v2 *im = server->input_method;
	if (!im || !server->active_text_input || !server->active_text_input->ti->current_enabled)
		return;
	struct wlr_text_input_v3 *ti = server->active_text_input->ti;
	if (im->current.preedit.text)
		wlr_text_input_v3_send_preedit_string(ti, im->current.preedit.text,
			im->current.preedit.cursor_begin, im->current.preedit.cursor_end);
	if (im->current.commit_text)
		wlr_text_input_v3_send_commit_string(ti, im->current.commit_text);
	if (im->current.delete.before_length || im->current.delete.after_length)
		wlr_text_input_v3_send_delete_surrounding_text(ti,
			im->current.delete.before_length, im->current.delete.after_length);
	wlr_text_input_v3_send_done(ti);
}

static void on_ime_popup_commit(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_ime_popup *ip = wl_container_of(l, ip, commit);
	struct elmira_server *server = ip->server;
	if (server->active_text_input && server->focused_view) {
		struct wlr_box crect = server->active_text_input->ti->current.cursor_rectangle;
		int px = server->focused_view->geom.x + crect.x;
		int py = server->focused_view->geom.y + crect.y + crect.height;
		wlr_scene_node_set_position(&ip->tree->node, px, py);
	}
}

static void on_ime_popup_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_ime_popup *ip = wl_container_of(l, ip, destroy);
	wl_list_remove(&ip->commit.link);
	wl_list_remove(&ip->destroy.link);
	wlr_scene_node_destroy(&ip->tree->node);
	free(ip);
}

static void on_ime_new_popup(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, ime_new_popup);
	struct wlr_input_popup_surface_v2 *popup = d;
	struct elmira_ime_popup *ip = elmira_calloc(1, sizeof(*ip));
	ip->server = server;
	ip->popup = popup;
	ip->tree = wlr_scene_tree_create(server->layers[LYR_OVERLAY]);
	wlr_scene_surface_create(ip->tree, popup->surface);
	ip->commit.notify = on_ime_popup_commit;
	wl_signal_add(&popup->surface->events.commit, &ip->commit);
	ip->destroy.notify = on_ime_popup_destroy;
	wl_signal_add(&popup->events.destroy, &ip->destroy);
}

static void on_ime_grab_kbd_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, ime_grab_kbd_destroy);
	wl_list_remove(&server->ime_grab_kbd_destroy.link);
	server->ime_kbd_grab = NULL;
}

static void on_ime_grab_kbd(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, ime_grab_kbd);
	struct wlr_input_method_keyboard_grab_v2 *grab = d;
	server->ime_kbd_grab = grab;
	wlr_input_method_keyboard_grab_v2_set_keyboard(grab, &server->keyboard_group->keyboard);
	server->ime_grab_kbd_destroy.notify = on_ime_grab_kbd_destroy;
	wl_signal_add(&grab->events.destroy, &server->ime_grab_kbd_destroy);
}

static void on_ime_destroy(struct wl_listener *l, void *d) {
	(void)d;
	struct elmira_server *server = wl_container_of(l, server, ime_destroy);
	wl_list_remove(&server->ime_commit.link);
	wl_list_remove(&server->ime_new_popup.link);
	wl_list_remove(&server->ime_grab_kbd.link);
	wl_list_remove(&server->ime_destroy.link);
	server->input_method = NULL;
}

static void on_new_input_method(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, new_input_method);
	struct wlr_input_method_v2 *im = d;
	if (server->input_method) {
		wlr_input_method_v2_send_unavailable(im);
		return;
	}
	server->input_method = im;
	server->ime_commit.notify = on_ime_commit;
	wl_signal_add(&im->events.commit, &server->ime_commit);
	server->ime_new_popup.notify = on_ime_new_popup;
	wl_signal_add(&im->events.new_popup_surface, &server->ime_new_popup);
	server->ime_grab_kbd.notify = on_ime_grab_kbd;
	wl_signal_add(&im->events.grab_keyboard, &server->ime_grab_kbd);
	server->ime_destroy.notify = on_ime_destroy;
	wl_signal_add(&im->events.destroy, &server->ime_destroy);
}

void input_update_ime_focus(struct elmira_server *server, struct wlr_surface *surface) {
	struct elmira_text_input *eti;
	struct wl_client *target_client = surface ? wl_resource_get_client(surface->resource) : NULL;
	wl_list_for_each(eti, &server->text_inputs, link) {
		if (eti->ti->focused_surface && eti->ti->focused_surface != surface) {
			if (server->active_text_input == eti) {
				server->active_text_input = NULL;
				if (server->input_method) {
					wlr_input_method_v2_send_deactivate(server->input_method);
					wlr_input_method_v2_send_done(server->input_method);
				}
			}
			wlr_text_input_v3_send_leave(eti->ti);
		}
		if (surface && target_client == wl_resource_get_client(eti->ti->resource))
			wlr_text_input_v3_send_enter(eti->ti, surface);
	}
}

static void on_set_selection(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, request_set_selection);
	struct wlr_seat_request_set_selection_event *ev = d;
	wlr_seat_set_selection(server->seat, ev->source, ev->serial);
}

static void on_set_primary_selection(struct wl_listener *l, void *d) {
	struct elmira_server *server = wl_container_of(l, server, request_set_primary_selection);
	struct wlr_seat_request_set_primary_selection_event *ev = d;
	wlr_seat_set_primary_selection(server->seat, ev->source, ev->serial);
}

void input_subsystem_init(struct elmira_server *server) {
	wl_list_init(&g_pointer_devs);
	g_pointer_devs_inited = true;

	server->seat = wlr_seat_create(server->display, "seat0");
	server->cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(server->cursor, server->output_layout);
	server->cursor_mgr = wlr_xcursor_manager_create(NULL, 24);
	server->cursor_shape_mgr = wlr_cursor_shape_manager_v1_create(server->display, 1);
	server->pointer_constraints = wlr_pointer_constraints_v1_create(server->display);
	server->relative_pointer_mgr = wlr_relative_pointer_manager_v1_create(server->display);

	server->keyboard_group = wlr_keyboard_group_create();
	struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if (km) {
		wlr_keyboard_set_keymap(&server->keyboard_group->keyboard, km);
		xkb_keymap_unref(km);
	}
	xkb_context_unref(ctx);
	wlr_keyboard_set_repeat_info(&server->keyboard_group->keyboard, 30, 300);

	server->kbd_group_key.notify = on_kbd_key;
	wl_signal_add(&server->keyboard_group->keyboard.events.key, &server->kbd_group_key);
	server->kbd_group_modifiers.notify = on_kbd_modifiers;
	wl_signal_add(&server->keyboard_group->keyboard.events.modifiers, &server->kbd_group_modifiers);

	server->cursor_motion.notify = on_cursor_motion;
	wl_signal_add(&server->cursor->events.motion, &server->cursor_motion);
	server->cursor_motion_absolute.notify = on_cursor_motion_abs;
	wl_signal_add(&server->cursor->events.motion_absolute, &server->cursor_motion_absolute);
	server->cursor_button.notify = on_cursor_button;
	wl_signal_add(&server->cursor->events.button, &server->cursor_button);
	server->cursor_axis.notify = on_cursor_axis;
	wl_signal_add(&server->cursor->events.axis, &server->cursor_axis);
	server->cursor_frame.notify = on_cursor_frame;
	wl_signal_add(&server->cursor->events.frame, &server->cursor_frame);

	server->request_set_cursor.notify = on_request_set_cursor;
	wl_signal_add(&server->seat->events.request_set_cursor, &server->request_set_cursor);
	server->request_set_shape.notify = on_request_set_shape;
	wl_signal_add(&server->cursor_shape_mgr->events.request_set_shape, &server->request_set_shape);
	server->request_set_selection.notify = on_set_selection;
	wl_signal_add(&server->seat->events.request_set_selection, &server->request_set_selection);
	server->request_set_primary_selection.notify = on_set_primary_selection;
	wl_signal_add(&server->seat->events.request_set_primary_selection, &server->request_set_primary_selection);

	server->new_input.notify = on_new_input;
	wl_signal_add(&server->backend->events.new_input, &server->new_input);

	server->virtual_keyboard_mgr = wlr_virtual_keyboard_manager_v1_create(server->display);
	server->new_virtual_keyboard.notify = on_new_virtual_kbd;
	wl_signal_add(&server->virtual_keyboard_mgr->events.new_virtual_keyboard, &server->new_virtual_keyboard);

	server->virtual_pointer_mgr = wlr_virtual_pointer_manager_v1_create(server->display);
	server->new_virtual_pointer.notify = on_new_virtual_ptr;
	wl_signal_add(&server->virtual_pointer_mgr->events.new_virtual_pointer, &server->new_virtual_pointer);

	server->text_input_mgr = wlr_text_input_manager_v3_create(server->display);
	server->new_text_input.notify = on_new_text_input;
	wl_signal_add(&server->text_input_mgr->events.new_text_input, &server->new_text_input);

	server->input_method_mgr = wlr_input_method_manager_v2_create(server->display);
	server->new_input_method.notify = on_new_input_method;
	wl_signal_add(&server->input_method_mgr->events.new_input_method, &server->new_input_method);
}

void input_subsystem_finish(struct elmira_server *server) {
	wl_list_remove(&server->kbd_group_key.link);
	wl_list_remove(&server->kbd_group_modifiers.link);
	wl_list_remove(&server->cursor_motion.link);
	wl_list_remove(&server->cursor_motion_absolute.link);
	wl_list_remove(&server->cursor_button.link);
	wl_list_remove(&server->cursor_axis.link);
	wl_list_remove(&server->cursor_frame.link);
	wl_list_remove(&server->request_set_cursor.link);
	wl_list_remove(&server->request_set_shape.link);
	wl_list_remove(&server->request_set_selection.link);
	wl_list_remove(&server->request_set_primary_selection.link);
	wl_list_remove(&server->new_input.link);
	wl_list_remove(&server->new_virtual_keyboard.link);
	wl_list_remove(&server->new_virtual_pointer.link);
	wl_list_remove(&server->new_text_input.link);
	wl_list_remove(&server->new_input_method.link);

	struct elmira_pointer_device *pd, *ptmp;
	wl_list_for_each_safe(pd, ptmp, &g_pointer_devs, link) {
		wl_list_remove(&pd->destroy.link);
		wl_list_remove(&pd->link);
		free(pd);
	}
	struct elmira_text_input *eti, *ttmp;
	wl_list_for_each_safe(eti, ttmp, &server->text_inputs, link) {
		wl_list_remove(&eti->enable.link);
		wl_list_remove(&eti->commit.link);
		wl_list_remove(&eti->disable.link);
		wl_list_remove(&eti->destroy.link);
		wl_list_remove(&eti->link);
		free(eti);
	}

	if (server->cursor_mgr) {
		wlr_xcursor_manager_destroy(server->cursor_mgr);
		server->cursor_mgr = NULL;
	}
	if (server->cursor) {
		wlr_cursor_destroy(server->cursor);
		server->cursor = NULL;
	}
	if (server->keyboard_group) {
		wlr_keyboard_group_destroy(server->keyboard_group);
		server->keyboard_group = NULL;
	}
}
