#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace rsob {

// Splits a command the way a POSIX shell would, without expansion.
std::vector<std::string> shell_split(std::string_view command);
std::string shell_quote(const std::string& word);
std::string shell_join(const std::vector<std::string>& words);

// Escapes a test name for ctest -R.
std::string cmake_regex_escape(std::string_view name);

std::string trim(std::string_view s);
std::vector<std::string> split_lines(std::string_view s);
std::string join(const std::vector<std::string>& parts, std::string_view sep);
// Without the colours that Ninja and compilers add when CLICOLOR_FORCE or the like is set.
std::string without_colours(std::string_view s);
// Replaces bytes that are not valid UTF-8 and drops control characters other than newline and tab.
std::string printable(std::string_view s);

}  // namespace rsob
