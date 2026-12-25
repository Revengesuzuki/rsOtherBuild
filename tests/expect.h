#pragma once
#include <iostream>
#include <string>

inline int failures = 0;

template <class A, class B>
void expect_equal(const A& got, const B& want, const char* what, int line) {
    if (got == want) return;
    ++failures;
    std::cerr << "line " << line << ": " << what << "\n  got:    " << got << "\n  wanted: " << want << "\n";
}

#define EXPECT_EQ(got, want) expect_equal(got, want, #got, __LINE__)
#define EXPECT(cond) expect_equal(static_cast<bool>(cond), true, #cond, __LINE__)
#define EXPECT_THROWS(expr)                     \
    do {                                        \
        bool threw = false;                     \
        try { (void)(expr); }                   \
        catch (const std::runtime_error&) { threw = true; } \
        expect_equal(threw, true, #expr " throws", __LINE__); \
    } while (false)
