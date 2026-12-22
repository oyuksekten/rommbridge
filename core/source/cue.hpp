#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Whether a .cue file names at least one track file, and only files in `tracks`, written exactly the same.
bool cue_matches(std::string_view cue, const std::vector<std::string>& tracks);

}  // namespace rb
