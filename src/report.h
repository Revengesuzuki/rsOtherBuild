#pragma once
#include <string>

#include "check.h"

namespace rsob {

std::string text_report(const Report& r);
constexpr const char* markdown_heading = "## rsOtherBuild\n\n";
std::string markdown_report(const Report& r);
std::string json_report(const Report& r);

}  // namespace rsob
