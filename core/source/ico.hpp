#pragma once
#include <string_view>

namespace rb {

// The largest PNG inside an icon file (.ico), or empty. The view is into the file.
// Only its mark is checked, so it can still be a damaged picture.
std::string_view png_in_ico(std::string_view file);

}  // namespace rb
