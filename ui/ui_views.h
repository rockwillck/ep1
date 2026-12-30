#pragma once

#include "gfx.h"
#include "../core/app/groovebox_app.h"

namespace elz {
namespace ui {

/* Render the full 240x320 OP-1 Matte Dark UI into Canvas */
void render_app(Canvas& g, const GrooveboxApp& app, uint32_t now_ms);

/* Render sleek minimalist EP1 OS boot splash & progress bar (shown immediately at startup!) */
void render_boot_splash(Canvas& g, const char* stage, const char* detail, int pct);

} // namespace ui
} // namespace elz
