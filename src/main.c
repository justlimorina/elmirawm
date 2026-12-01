// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include "config_loader.h"
#include "log.h"
#include "server.h"
#include "util.h"

static int on_sigterm(int sig, void *data) {
	struct elmira_server *server = data;
	elmira_log(ELMIRA_LOG_INFO, "received signal %d, shutting down", sig);
	wl_display_terminate(server->display);
	return 0;
}

static int on_sighup(int sig, void *data) {
	(void)sig;
	struct elmira_server *server = data;
	server_reload_config(server);
	return 0;
}

static int on_sigchld(int sig, void *data) {
	(void)sig;
	(void)data;
	while (waitpid(-1, NULL, WNOHANG) > 0) {
	}
	return 0;
}

void server_reload_config(struct elmira_server *server) {
	if (reload_config_safe()) {
		elmira_log(ELMIRA_LOG_INFO, "reloaded configuration successfully");
		input_hide_menu(server);
		input_reapply_pointer_config(server);
		view_refresh_all_decorations(server);
		view_arrange_views(server);
	} else {
		elmira_log(ELMIRA_LOG_WARN, "configuration syntax error; keeping active settings");
	}
}

int main(int argc, char *argv[]) {
	enum elmira_log_level log_lvl = ELMIRA_LOG_INFO;
	const char *startup_cmd = NULL;
	int opt;

	while ((opt = getopt(argc, argv, "dhs:v")) != -1) {
		switch (opt) {
		case 'd':
			log_lvl = ELMIRA_LOG_DEBUG;
			break;
		case 's':
			startup_cmd = optarg;
			break;
		case 'v':
			printf("elmirawm %s\n", VERSION);
			return EXIT_SUCCESS;
		case 'h':
		default:
			fprintf(stderr, "Usage: %s [-d] [-v] [-s startup_command]\n", argv[0]);
			return (opt == 'h') ? EXIT_SUCCESS : EXIT_FAILURE;
		}
	}

	elmira_log_init(log_lvl);
	load_config();

	struct elmira_server server = {0};
	wl_list_init(&server.outputs);
	wl_list_init(&server.views);
	wl_list_init(&server.layer_surfaces);
	wl_list_init(&server.text_inputs);

	server.display = wl_display_create();
	if (!server.display) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to create wl_display");
		free_config();
		return EXIT_FAILURE;
	}
	server.event_loop = wl_display_get_event_loop(server.display);

	server.backend = wlr_backend_autocreate(server.event_loop, &server.session);
	if (!server.backend) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to create wlr_backend");
		goto err_display;
	}

	server.renderer = wlr_renderer_autocreate(server.backend);
	if (!server.renderer || !wlr_renderer_init_wl_display(server.renderer, server.display)) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to initialize wlr_renderer");
		goto err_display;
	}

	server.allocator = wlr_allocator_autocreate(server.backend, server.renderer);
	if (!server.allocator) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to create wlr_allocator");
		goto err_display;
	}

	server.compositor = wlr_compositor_create(server.display, 6, server.renderer);
	wlr_subcompositor_create(server.display);
	wlr_data_device_manager_create(server.display);
	wlr_data_control_manager_v1_create(server.display);
	wlr_primary_selection_v1_device_manager_create(server.display);
	wlr_viewporter_create(server.display);
	wlr_single_pixel_buffer_manager_v1_create(server.display);
	wlr_fractional_scale_manager_v1_create(server.display, 1);
	wlr_screencopy_manager_v1_create(server.display);

	server.scene = wlr_scene_create();
	for (int i = 0; i < NUM_LAYERS; i++)
		server.layers[i] = wlr_scene_tree_create(&server.scene->tree);

	float snap_col[4] = {0.816f, 0.737f, 1.0f, 0.25f};
	server.snap_preview = wlr_scene_rect_create(server.layers[LYR_TOP], 0, 0, snap_col);
	wlr_scene_node_set_enabled(&server.snap_preview->node, false);

	output_subsystem_init(&server);
	wlr_xdg_output_manager_v1_create(server.display, server.output_layout);
	view_subsystem_init(&server);
	input_subsystem_init(&server);
#ifdef XWAYLAND
	xwayland_subsystem_init(&server);
#endif

	struct wl_event_source *sigint_src = wl_event_loop_add_signal(
		server.event_loop, SIGINT, on_sigterm, &server);
	struct wl_event_source *sigterm_src = wl_event_loop_add_signal(
		server.event_loop, SIGTERM, on_sigterm, &server);
	struct wl_event_source *sighup_src = wl_event_loop_add_signal(
		server.event_loop, SIGHUP, on_sighup, &server);
	struct wl_event_source *sigchld_src = wl_event_loop_add_signal(
		server.event_loop, SIGCHLD, on_sigchld, &server);

	const char *socket = wl_display_add_socket_auto(server.display);
	if (!socket) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to open Wayland socket");
		goto err_sources;
	}

	if (!wlr_backend_start(server.backend)) {
		elmira_log(ELMIRA_LOG_ERROR, "failed to start wlr_backend");
		goto err_sources;
	}

	setenv("WAYLAND_DISPLAY", socket, 1);
	elmira_log(ELMIRA_LOG_INFO, "elmirawm %s listening on WAYLAND_DISPLAY=%s", VERSION, socket);

	if (g_config.shell_enable && g_config.shell_cmd && g_config.shell_cmd[0])
		elmira_spawn_cmd(g_config.shell_cmd);

	for (int i = 0; i < g_config.autostart_count; i++)
		elmira_spawn_cmd(g_config.autostart_cmds[i]);

	if (startup_cmd)
		elmira_spawn_cmd(startup_cmd);

	wl_display_run(server.display);

	server.shutting_down = true;
	input_subsystem_finish(&server);
	view_subsystem_finish(&server);
	output_subsystem_finish(&server);
#ifdef XWAYLAND
	xwayland_subsystem_finish(&server);
#endif
	wl_display_destroy_clients(server.display);
err_sources:
	if (sigint_src) wl_event_source_remove(sigint_src);
	if (sigterm_src) wl_event_source_remove(sigterm_src);
	if (sighup_src) wl_event_source_remove(sighup_src);
	if (sigchld_src) wl_event_source_remove(sigchld_src);
	wlr_scene_node_destroy(&server.scene->tree.node);
	wlr_output_layout_destroy(server.output_layout);
err_display:
	wl_display_destroy(server.display);
	if (server.allocator) wlr_allocator_destroy(server.allocator);
	if (server.renderer) wlr_renderer_destroy(server.renderer);
	free_config();
	return EXIT_SUCCESS;
}
