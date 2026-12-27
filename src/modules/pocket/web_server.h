#pragma once
#include <string>

namespace web {
struct Activity {
    std::string name;
    int percent = -1; // -1 = nothing is running
    unsigned changes = 0;
};
Activity activity();
} // namespace web
