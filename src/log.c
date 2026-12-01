// SPDX-License-Identifier: MIT
#define _POSIX_C_SOURCE 200809L
#include <stdarg.h>
#include <stdio.h>
#include <time.h>
#include "log.h"

static enum elmira_log_level g_log_level = ELMIRA_LOG_INFO;

static const char *level_tag(enum elmira_log_level lvl) {
	switch (lvl) {
	case ELMIRA_LOG_ERROR: return "ERROR";
	case ELMIRA_LOG_WARN:  return "WARN";
	case ELMIRA_LOG_INFO:  return "INFO";
	case ELMIRA_LOG_DEBUG: return "DEBUG";
	}
	return "INFO";
}

static void wlr_log_bridge(enum wlr_log_importance imp, const char *fmt, va_list args) {
	enum elmira_log_level lvl = ELMIRA_LOG_DEBUG;
	if (imp == WLR_ERROR)
		lvl = ELMIRA_LOG_ERROR;
	else if (imp == WLR_INFO)
		lvl = ELMIRA_LOG_INFO;
	if (lvl > g_log_level)
		return;
	fprintf(stderr, "[wlr/%s] ", level_tag(lvl));
	vfprintf(stderr, fmt, args);
	fputc('\n', stderr);
}

void elmira_log_init(enum elmira_log_level level) {
	g_log_level = level;
	enum wlr_log_importance wlr_imp = (level >= ELMIRA_LOG_DEBUG) ? WLR_DEBUG : WLR_INFO;
	wlr_log_init(wlr_imp, wlr_log_bridge);
}

void elmira_log(enum elmira_log_level level, const char *fmt, ...) {
	if (level > g_log_level)
		return;
	struct timespec ts;
	struct tm tm_now;
	char tbuf[32];
	clock_gettime(CLOCK_REALTIME, &ts);
	localtime_r(&ts.tv_sec, &tm_now);
	strftime(tbuf, sizeof(tbuf), "%H:%M:%S", &tm_now);

	fprintf(stderr, "[%s.%03ld] [%s] ", tbuf, ts.tv_nsec / 1000000L, level_tag(level));
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}
