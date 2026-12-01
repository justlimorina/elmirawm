// SPDX-License-Identifier: MIT
#ifndef ELMIRA_SERVER_H
#define ELMIRA_SERVER_H

#include <stdbool.h>
#include <stdint.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/session.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_input_method_v2.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_output_power_management_v1.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_text_input_v3.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/box.h>

#ifdef XWAYLAND
#include <wlr/xwayland.h>
#endif

enum elmira_layer {
	LYR_BG = 0,
	LYR_BOTTOM,
	LYR_TILE,
	LYR_FLOAT,
	LYR_TOP,
	LYR_OVERLAY,
	LYR_MENU,
	NUM_LAYERS,
};

enum elmira_snap {
	SNAP_NONE = 0,
	SNAP_LEFT,
	SNAP_RIGHT,
	SNAP_TOP_LEFT,
	SNAP_TOP_RIGHT,
	SNAP_BOTTOM_LEFT,
	SNAP_BOTTOM_RIGHT,
	SNAP_MAXIMIZE,
};

enum elmira_cursor_mode {
	CURSOR_PASSTHROUGH = 0,
	CURSOR_MOVE,
	CURSOR_RESIZE,
};

struct elmira_server;
struct elmira_output;

struct elmira_view {
	struct wl_list link;
	struct elmira_server *server;
	struct elmira_output *output;

	bool is_x11;
	struct wlr_xdg_toplevel *xdg_toplevel;
#ifdef XWAYLAND
	struct wlr_xwayland_surface *xwayland_surface;
#endif
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wlr_foreign_toplevel_handle_v1 *foreign_toplevel;

	struct wlr_scene_tree *scene_tree;
	struct wlr_scene_tree *surface_tree;
	struct wlr_scene_buffer *shadow_buf;
	struct wlr_scene_buffer *border_buf;

	struct wlr_box geom;
	struct wlr_box saved_geom;

	bool mapped;
	bool is_floating;
	bool is_maximized;
	bool is_fullscreen;
	bool is_minimized;
	bool client_csd_only;

	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
	struct wl_listener request_move;
	struct wl_listener request_resize;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
	struct wl_listener request_minimize;
	struct wl_listener set_title;
	struct wl_listener set_app_id;
	struct wl_listener new_decoration_destroy;
	struct wl_listener decoration_request_mode;

#ifdef XWAYLAND
	struct wl_listener associate;
	struct wl_listener dissociate;
	struct wl_listener request_configure;
	struct wl_listener request_activate;
#endif

	struct wl_listener foreign_activate;
	struct wl_listener foreign_close;
	struct wl_listener foreign_maximize;
	struct wl_listener foreign_fullscreen;
	struct wl_listener foreign_minimize;
};

struct elmira_output {
	struct wl_list link;
	struct elmira_server *server;
	struct wlr_output *wlr_output;
	struct wlr_scene_output *scene_output;

	struct wlr_box full_area;
	struct wlr_box usable_area;

	struct wl_listener frame;
	struct wl_listener request_state;
	struct wl_listener destroy;
};

struct elmira_layer_surface {
	struct wl_list link;
	struct elmira_server *server;
	struct elmira_output *output;
	struct wlr_layer_surface_v1 *layer_surface;
	struct wlr_scene_layer_surface_v1 *scene_layer;

	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
	struct wl_listener new_popup;
};

struct elmira_text_input {
	struct wl_list link;
	struct elmira_server *server;
	struct wlr_text_input_v3 *ti;
	struct wl_listener enable;
	struct wl_listener commit;
	struct wl_listener disable;
	struct wl_listener destroy;
};

struct elmira_ime_popup {
	struct elmira_server *server;
	struct wlr_input_popup_surface_v2 *popup;
	struct wlr_scene_tree *tree;
	struct wl_listener destroy;
	struct wl_listener commit;
};

struct elmira_server {
	struct wl_display *display;
	struct wl_event_loop *event_loop;
	struct wlr_backend *backend;
	struct wlr_session *session;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_compositor *compositor;

	struct wlr_scene *scene;
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_scene_tree *layers[NUM_LAYERS];
	struct wlr_scene_rect *snap_preview;

	struct wlr_output_layout *output_layout;
	struct wl_list outputs;
	struct wl_list views;
	struct wl_list layer_surfaces;

	struct wlr_xdg_shell *xdg_shell;
	struct wlr_xdg_decoration_manager_v1 *xdg_decoration_mgr;
	struct wlr_layer_shell_v1 *layer_shell;
	struct wlr_foreign_toplevel_manager_v1 *foreign_toplevel_mgr;
	struct wlr_output_manager_v1 *output_mgr;
	struct wlr_output_power_manager_v1 *output_power_mgr;
	struct wlr_cursor_shape_manager_v1 *cursor_shape_mgr;
	struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_mgr;
	struct wlr_virtual_pointer_manager_v1 *virtual_pointer_mgr;
	struct wlr_text_input_manager_v3 *text_input_mgr;
	struct wlr_input_method_manager_v2 *input_method_mgr;
	struct wlr_pointer_constraints_v1 *pointer_constraints;
	struct wlr_relative_pointer_manager_v1 *relative_pointer_mgr;

	struct wlr_seat *seat;
	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_mgr;
	struct wlr_keyboard_group *keyboard_group;

	enum elmira_cursor_mode cursor_mode;
	struct elmira_view *grabbed_view;
	double grab_x, grab_y;
	struct wlr_box grab_geobox;
	uint32_t resize_edges;
	enum elmira_snap snap_state;

	struct elmira_view *focused_view;
	bool shutting_down;
	bool tiling_mode;
	bool super_tap_candidate;
	uint32_t last_mods;

	/* Desktop right-click menu */
	struct wlr_scene_buffer *menu_buf;
	struct wlr_box menu_box;
	int menu_hover;
	bool menu_visible;

	/* IME relay */
	struct wl_list text_inputs;
	struct elmira_text_input *active_text_input;
	struct wlr_input_method_v2 *input_method;
	struct wlr_input_method_keyboard_grab_v2 *ime_kbd_grab;

#ifdef XWAYLAND
	struct wlr_xwayland *xwayland;
	struct wl_listener xwayland_ready;
	struct wl_listener xwayland_new_surface;
#endif

	struct wl_listener new_output;
	struct wl_listener output_layout_change;
	struct wl_listener output_mgr_apply;
	struct wl_listener output_mgr_test;
	struct wl_listener output_power_set_mode;
	struct wl_listener new_xdg_toplevel;
	struct wl_listener new_xdg_popup;
	struct wl_listener new_toplevel_decoration;
	struct wl_listener new_layer_surface;
	struct wl_listener new_input;
	struct wl_listener new_virtual_keyboard;
	struct wl_listener new_virtual_pointer;
	struct wl_listener new_text_input;
	struct wl_listener new_input_method;
	struct wl_listener ime_commit;
	struct wl_listener ime_new_popup;
	struct wl_listener ime_grab_kbd;
	struct wl_listener ime_grab_kbd_destroy;
	struct wl_listener ime_destroy;
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	struct wl_listener request_set_cursor;
	struct wl_listener request_set_shape;
	struct wl_listener request_set_selection;
	struct wl_listener request_set_primary_selection;
	struct wl_listener kbd_group_key;
	struct wl_listener kbd_group_modifiers;
	struct wl_listener xdg_activation_request;
};

/* output.c */
void output_subsystem_init(struct elmira_server *server);
void output_subsystem_finish(struct elmira_server *server);
struct elmira_output *output_pick_active(struct elmira_server *server);
struct elmira_output *output_at_point(struct elmira_server *server, double lx, double ly);
void output_arrange_layers(struct elmira_output *output);
void output_update_manager_config(struct elmira_server *server);
double output_scale_for_box(struct elmira_server *server, const struct wlr_box *box);

/* view.c */
void view_subsystem_init(struct elmira_server *server);
void view_subsystem_finish(struct elmira_server *server);
void view_place_initial(struct elmira_view *view, int pref_w, int pref_h);
void view_set_geometry(struct elmira_view *view, struct wlr_box box);
void view_focus(struct elmira_view *view, struct wlr_surface *surface);
void view_focus_next(struct elmira_server *server);
void view_update_decorations(struct elmira_view *view);
void view_refresh_all_decorations(struct elmira_server *server);
void view_set_maximized(struct elmira_view *view, bool maximized);
void view_set_fullscreen(struct elmira_view *view, bool fullscreen);
void view_set_minimized(struct elmira_view *view, bool minimized);
void view_restore_minimized(struct elmira_server *server);
void view_close(struct elmira_view *view);
void view_arrange_views(struct elmira_server *server);
void view_begin_interactive(struct elmira_view *view, enum elmira_cursor_mode mode, uint32_t edges);
void view_create_foreign_toplevel(struct elmira_view *view);
void view_update_foreign_toplevel(struct elmira_view *view);
void view_destroy_foreign_toplevel(struct elmira_view *view);
const char *view_get_title(struct elmira_view *view);
const char *view_get_app_id(struct elmira_view *view);
struct wlr_surface *view_get_wlr_surface(struct elmira_view *view);
struct wlr_scene_tree *view_popup_parent_tree(struct elmira_server *server, struct wlr_surface *parent);

/* input.c */
void input_subsystem_init(struct elmira_server *server);
void input_subsystem_finish(struct elmira_server *server);
void input_update_ime_focus(struct elmira_server *server, struct wlr_surface *surface);
void input_hide_menu(struct elmira_server *server);
void input_update_snap_preview(struct elmira_server *server, enum elmira_snap snap, struct elmira_output *out);
enum elmira_snap input_detect_snap(double cx, double cy, struct elmira_output *out);
struct wlr_box input_snap_geometry(enum elmira_snap snap, struct elmira_output *out, int gaps);
void input_reapply_pointer_config(struct elmira_server *server);

/* xwayland.c */
#ifdef XWAYLAND
void xwayland_subsystem_init(struct elmira_server *server);
void xwayland_subsystem_finish(struct elmira_server *server);
#endif

/* main.c helper */
void server_reload_config(struct elmira_server *server);

#endif /* ELMIRA_SERVER_H */
