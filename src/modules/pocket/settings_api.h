#pragma once
// Settings for the page on the phone. One table describes them, the page builds itself from it.
#include <string>

namespace settings {

std::string json();
// value is what the page sent. False with a reason when it is refused.
bool apply(const std::string &key, const std::string &value, std::string &error);
// True once after a change that needs the screen to be drawn again.
bool takeLookChanged();

} // namespace settings
