#include "json.h"

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

#include "text.h"

namespace rsob {
namespace {

class Parser {
public:
    explicit Parser(std::string_view t) : s_(t) {}

    Json document() {
        Json v = value(0);
        space();
        if (i_ != s_.size()) fail("text after the end");
        return v;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error("JSON: " + std::string(what) + " at byte " + std::to_string(i_));
    }
    void space() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }
    char peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }
    bool eat(std::string_view w) {
        if (s_.substr(i_, w.size()) != w) return false;
        i_ += w.size();
        return true;
    }

    Json value(int depth) {
        if (depth > 200) fail("nesting too deep");
        space();
        Json v;
        switch (peek()) {
            case '{': {
                v.type = Json::Type::object;
                ++i_;
                space();
                if (eat("}")) return v;
                while (true) {
                    space();
                    if (peek() != '"') fail("expected a key");
                    std::string key = string();
                    space();
                    if (!eat(":")) fail("expected ':'");
                    v.object[key] = value(depth + 1);
                    space();
                    if (eat("}")) return v;
                    if (!eat(",")) fail("expected ',' or '}'");
                }
            }
            case '[': {
                v.type = Json::Type::array;
                ++i_;
                space();
                if (eat("]")) return v;
                while (true) {
                    v.array.push_back(value(depth + 1));
                    space();
                    if (eat("]")) return v;
                    if (!eat(",")) fail("expected ',' or ']'");
                }
            }
            case '"':
                v.type = Json::Type::string;
                v.string = string();
                return v;
            default: break;
        }
        if (eat("true")) { v.type = Json::Type::boolean; v.boolean = true; return v; }
        if (eat("false")) { v.type = Json::Type::boolean; return v; }
        if (eat("null")) return v;
        size_t start = i_;
        while (i_ < s_.size() && std::string_view("+-.eE0123456789").find(s_[i_]) != std::string_view::npos) ++i_;
        if (start == i_) fail("unexpected character");
        std::string digits(s_.substr(start, i_ - start));
        char* end = nullptr;
        v.type = Json::Type::number;
        v.number = std::strtod(digits.c_str(), &end);
        if (*end) fail("bad number");
        return v;
    }

    unsigned hex4() {
        unsigned v = 0;
        for (int k = 0; k < 4; ++k, ++i_) {
            char c = peek();
            v <<= 4;
            if (c >= '0' && c <= '9') v += static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') v += static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v += static_cast<unsigned>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }

    std::string string() {
        std::string out;
        ++i_;
        while (true) {
            if (i_ >= s_.size()) fail("unterminated string");
            char c = s_[i_++];
            if (c == '"') return out;
            if (c != '\\') { out += c; continue; }
            if (i_ >= s_.size()) fail("unterminated string");
            switch (char e = s_[i_++]) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    unsigned u = hex4();
                    if (u >= 0xD800 && u < 0xDC00 && eat("\\u")) u = 0x10000 + ((u - 0xD800) << 10) + (hex4() - 0xDC00);
                    auto put = [&](unsigned b) { out += static_cast<char>(static_cast<unsigned char>(b)); };
                    if (u < 0x80) put(u);
                    else if (u < 0x800) { put(0xC0 | (u >> 6)); put(0x80 | (u & 63)); }
                    else if (u < 0x10000) { put(0xE0 | (u >> 12)); put(0x80 | ((u >> 6) & 63)); put(0x80 | (u & 63)); }
                    else { put(0xF0 | ((u >> 18) & 7)); put(0x80 | ((u >> 12) & 63)); put(0x80 | ((u >> 6) & 63)); put(0x80 | (u & 63)); }
                    break;
                }
                default: out += e;
            }
        }
    }

    std::string_view s_;
    size_t i_ = 0;
};

}  // namespace

const Json& Json::operator[](const std::string& key) const {
    static const Json none;
    auto it = object.find(key);
    return it == object.end() ? none : it->second;
}

Json Json::parse(std::string_view text) { return Parser(text).document(); }

std::string json_quote(std::string_view raw) {
    std::string out = "\"";
    for (char c : printable(raw)) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out + "\"";
}

}  // namespace rsob
