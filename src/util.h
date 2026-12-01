// SPDX-License-Identifier: MIT
#ifndef ELMIRA_UTIL_H
#define ELMIRA_UTIL_H

#include <stddef.h>

void *elmira_calloc(size_t count, size_t size);
void elmira_spawn_cmd(const char *cmd);
void elmira_chvt(unsigned int vt);

#endif /* ELMIRA_UTIL_H */
