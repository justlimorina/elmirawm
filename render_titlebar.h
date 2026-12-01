// SPDX-License-Identifier: MIT
#ifndef RENDER_TITLEBAR_H
#define RENDER_TITLEBAR_H

#include <wlr/types/wlr_buffer.h>

struct wlr_buffer *render_border_buffer(int width, int height, int bw,
		const float color[4], double radius, double scale);
struct wlr_buffer *render_shadow_buffer(int width, int height, int active, double scale);

#endif /* RENDER_TITLEBAR_H */
