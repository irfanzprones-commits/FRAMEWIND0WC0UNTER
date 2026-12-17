// Minimal test harness shared by the new test programs (same macros as test_core.cpp).
#pragma once
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

inline int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)
#define CHECK_EQ(a, b) do { g_checks++; auto _a = (a); auto _b = (b); if (!(_a == _b)) { g_fail++; std::printf("  FAIL %s:%d  %s == %s\n", __FILE__, __LINE__, #a, #b); } } while (0)
#define CHECK_MSG(c, msg) do { g_checks++; if (!(c)) { g_fail++; std::printf("  FAIL %s:%d  %s  [%s]\n", __FILE__, __LINE__, #c, std::string(msg).c_str()); } } while (0)
inline std::vector<std::pair<const char*, void (*)()>>& tests() { static std::vector<std::pair<const char*, void (*)()>> t; return t; }
#define TEST(name) static void name(); struct R_##name { R_##name() { tests().push_back({#name, &name}); } } r_##name; static void name()
inline int runAllTests() {
    for (auto& t : tests()) {
        int before = g_fail;
        t.second();
        std::printf("[%s] %s\n", g_fail == before ? " ok " : "FAIL", t.first);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
