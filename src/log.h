// SPDX-License-Identifier: MIT
#ifndef ELMIRA_LOG_H
#define ELMIRA_LOG_H

#include <wlr/util/log.h>

enum elmira_log_level {
	ELMIRA_LOG_ERROR = 0,
	ELMIRA_LOG_WARN,
	ELMIRA_LOG_INFO,
	ELMIRA_LOG_DEBUG,
};

void elmira_log_init(enum elmira_log_level level);
void elmira_log(enum elmira_log_level level, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));

#endif /* ELMIRA_LOG_H */
