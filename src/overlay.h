#pragma once

namespace snowmap::overlay {
bool install();
void uninstall();
bool debug_visible();
void set_debug_visible(bool v);
}  // namespace snowmap::overlay
