// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config_loader.h"
#include "toml.h"

ElmiraConfig g_config;

static void parse_hex_color(const char *hex, float color[4]) {
	unsigned int r = 0, g = 0, b = 0, a = 255;
	if (!hex || strlen(hex) < 7 || hex[0] != '#')
		return;
	if (strlen(hex) >= 9)
		sscanf(hex + 1, "%02x%02x%02x%02x", &r, &g, &b, &a);
	else
		sscanf(hex + 1, "%02x%02x%02x", &r, &g, &b);
	color[0] = r / 255.0f;
	color[1] = g / 255.0f;
	color[2] = b / 255.0f;
	color[3] = a / 255.0f;
}

static void add_menu_item_to(ElmiraConfig *cfg, const char *label, const char *cmd, const char *action) {
	MenuItem *grown = realloc(cfg->menu_items, (size_t)(cfg->menu_item_count + 1) * sizeof(MenuItem));
	if (!grown)
		return;
	cfg->menu_items = grown;
	cfg->menu_items[cfg->menu_item_count].label = label ? strdup(label) : NULL;
	cfg->menu_items[cfg->menu_item_count].cmd = cmd ? strdup(cmd) : NULL;
	cfg->menu_items[cfg->menu_item_count].action = action ? strdup(action) : NULL;
	cfg->menu_item_count++;
}

static void free_config_struct(ElmiraConfig *cfg) {
	free(cfg->terminal);
	free(cfg->launcher);
	free(cfg->shell_cmd);
	cfg->terminal = NULL;
	cfg->launcher = NULL;
	cfg->shell_cmd = NULL;

	if (cfg->menu_items) {
		for (int i = 0; i < cfg->menu_item_count; i++) {
			free(cfg->menu_items[i].label);
			free(cfg->menu_items[i].cmd);
			free(cfg->menu_items[i].action);
		}
		free(cfg->menu_items);
		cfg->menu_items = NULL;
		cfg->menu_item_count = 0;
	}

	if (cfg->autostart_cmds) {
		for (int i = 0; i < cfg->autostart_count; i++)
			free(cfg->autostart_cmds[i]);
		free(cfg->autostart_cmds);
		cfg->autostart_cmds = NULL;
		cfg->autostart_count = 0;
	}
}

static void init_defaults(ElmiraConfig *cfg) {
	memset(cfg, 0, sizeof(*cfg));
	cfg->terminal = strdup("ptyxis");
	cfg->launcher = strdup("fuzzel");
	cfg->border_radius = 16;
	cfg->border_width = 3;
	cfg->gaps = 8;
	cfg->natural_scroll = true;

	parse_hex_color("#D0BCFF", cfg->active_border_color);
	parse_hex_color("#49454F", cfg->inactive_border_color);

	add_menu_item_to(cfg, "Terminal", "ptyxis", NULL);
	add_menu_item_to(cfg, "Files", "nautilus", NULL);
	add_menu_item_to(cfg, "Browser", "firefox", NULL);
	add_menu_item_to(cfg, NULL, NULL, "separator");
	add_menu_item_to(cfg, "Applications", "fuzzel", NULL);
	add_menu_item_to(cfg, NULL, NULL, "separator");
	add_menu_item_to(cfg, "Reload Config", NULL, "reload");
	add_menu_item_to(cfg, "Exit Elmira", NULL, "quit");

	cfg->shell_cmd = strdup("amelia-shell");
	cfg->shell_enable = 0;
}

static bool parse_config_file(ElmiraConfig *cfg, bool *had_parse_error) {
	const char *home = getenv("HOME");
	char path[512];
	char errbuf[200];
	FILE *fp = NULL;
	toml_table_t *conf;
	toml_table_t *sec;

	*had_parse_error = false;
	init_defaults(cfg);
	if (!home)
		return true;

	snprintf(path, sizeof(path), "%s/.config/elmira/config.toml", home);
	fp = fopen(path, "r");
	if (!fp) {
		snprintf(path, sizeof(path), "%s/.config/elmirawm/config.toml", home);
		fp = fopen(path, "r");
	}
	if (!fp)
		return true;

	conf = toml_parse_file(fp, errbuf, sizeof(errbuf));
	fclose(fp);
	if (!conf) {
		fprintf(stderr, "[WARN] config parse error in %s: %s\n", path, errbuf);
		*had_parse_error = true;
		return false;
	}

	if ((sec = toml_table_in(conf, "general")) != NULL) {
		char *val = NULL;
		if (toml_string_in(sec, "terminal", &val) == 0 && val) {
			free(cfg->terminal);
			cfg->terminal = val;
		}
		val = NULL;
		if (toml_string_in(sec, "launcher", &val) == 0 && val) {
			free(cfg->launcher);
			cfg->launcher = val;
		}
	}

	if ((sec = toml_table_in(conf, "theme")) != NULL) {
		int64_t ival = 0;
		char *hex = NULL;
		if (toml_int_in(sec, "border_radius", &ival) == 0 && ival >= 0)
			cfg->border_radius = (int)ival;
		if (toml_int_in(sec, "border_width", &ival) == 0 && ival >= 0)
			cfg->border_width = (int)ival;
		if (toml_int_in(sec, "gaps", &ival) == 0 && ival >= 0)
			cfg->gaps = (int)ival;
		if (toml_string_in(sec, "active_border", &hex) == 0 && hex) {
			parse_hex_color(hex, cfg->active_border_color);
			free(hex);
		}
		hex = NULL;
		if (toml_string_in(sec, "inactive_border", &hex) == 0 && hex) {
			parse_hex_color(hex, cfg->inactive_border_color);
			free(hex);
		}
	}

	if ((sec = toml_table_in(conf, "input")) != NULL) {
		int bval = 1;
		if (toml_bool_in(sec, "natural_scroll", &bval) == 0)
			cfg->natural_scroll = (bval != 0);
	}

	if ((sec = toml_table_in(conf, "autostart")) != NULL) {
		toml_array_t *arr = toml_array_in(sec, "exec");
		int count = arr ? toml_array_nelem(arr) : 0;
		if (count > 0) {
			cfg->autostart_cmds = calloc((size_t)count, sizeof(char *));
			if (cfg->autostart_cmds) {
				for (int i = 0; i < count; i++) {
					char *cmd = NULL;
					if (toml_string_at(arr, i, &cmd) == 0 && cmd)
						cfg->autostart_cmds[cfg->autostart_count++] = cmd;
				}
			}
		}
	}

	if ((sec = toml_table_in(conf, "shell")) != NULL) {
		char *scmd = NULL;
		int bval = 0;
		if (toml_string_in(sec, "command", &scmd) == 0 && scmd) {
			free(cfg->shell_cmd);
			cfg->shell_cmd = scmd;
		}
		if (toml_bool_in(sec, "enable", &bval) == 0)
			cfg->shell_enable = bval;
	}

	{
		int item_idx = 0;
		bool custom_menu = false;
		toml_table_t *item_tab;
		while ((item_tab = toml_subtable_at(conf, "item", item_idx)) != NULL ||
		       (item_tab = toml_subtable_at(conf, "menu.item", item_idx)) != NULL) {
			char *lbl = NULL, *cmd = NULL, *act = NULL, *type = NULL;
			if (!custom_menu) {
				for (int i = 0; i < cfg->menu_item_count; i++) {
					free(cfg->menu_items[i].label);
					free(cfg->menu_items[i].cmd);
					free(cfg->menu_items[i].action);
				}
				free(cfg->menu_items);
				cfg->menu_items = NULL;
				cfg->menu_item_count = 0;
				custom_menu = true;
			}
			toml_string_in(item_tab, "label", &lbl);
			toml_string_in(item_tab, "cmd", &cmd);
			toml_string_in(item_tab, "action", &act);
			toml_string_in(item_tab, "type", &type);
			if (type && strcmp(type, "separator") == 0)
				add_menu_item_to(cfg, NULL, NULL, "separator");
			else
				add_menu_item_to(cfg, lbl, cmd, act);
			free(lbl);
			free(cmd);
			free(act);
			free(type);
			item_idx++;
		}
	}

	toml_free(conf);
	return true;
}

void load_config(void) {
	bool err = false;
	free_config_struct(&g_config);
	parse_config_file(&g_config, &err);
}

bool reload_config_safe(void) {
	ElmiraConfig next;
	bool err = false;
	if (!parse_config_file(&next, &err) || err) {
		/* Retain existing active config on syntax error */
		free_config_struct(&next);
		return false;
	}
	free_config_struct(&g_config);
	g_config = next;
	return true;
}

void free_config(void) {
	free_config_struct(&g_config);
}
