#pragma once
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rsob {

// Enough JSON to read compile_commands.json and ctest --show-only=json-v1.
struct Json {
    enum class Type { null, boolean, number, string, array, object };
    Type type = Type::null;
    bool boolean = false;
    double number = 0;
    std::string string;
    std::vector<Json> array;
    std::map<std::string, Json> object;

    // Returns a null value when the key is missing.
    const Json& operator[](const std::string& key) const;

    // Throws std::runtime_error on malformed input.
    static Json parse(std::string_view text);
};

std::string json_quote(std::string_view s);

}  // namespace rsob
