#pragma once
#include <string>

#include "check.h"

namespace rsob {

std::string text_report(const Report& r);
std::string markdown_report(const Report& r);
std::string json_report(const Report& r);

}  // namespace rsob
