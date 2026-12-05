#pragma once

#include <cstddef>
#include <string>

namespace dt_hook {

bool install_paint_shop_hook();
bool paint_shop_available();
const char* paint_shop_add(const std::string& id, const double (&rgb)[3]);
size_t paint_shop_count();
void paint_shop_truncate(size_t count);

} // namespace dt_hook
