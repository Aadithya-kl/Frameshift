#pragma once
// Small test harness: no download is needed to run the CPU tests.
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

struct Test { const char* name; std::function<void()> body; };
inline std::vector<Test>& tests() { static std::vector<Test> all; return all; }
struct Register { Register(const char* n, std::function<void()> f) { tests().push_back({n, std::move(f)}); } };
#define JOIN2(a, b) a##b
#define JOIN(a, b) JOIN2(a, b)
#define TEST(name) static void JOIN(test_, __LINE__)(); \
    static Register JOIN(reg_, __LINE__)(name, JOIN(test_, __LINE__)); static void JOIN(test_, __LINE__)()
#define CHECK(x) do { if (!(x)) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": " #x); } while (0)
#define CHECK_THROWS(x) do { bool threw = false; try { x; } catch (const std::exception&) { threw = true; } \
    if (!threw) throw std::runtime_error(std::string(__FILE__) + ":" + std::to_string(__LINE__) + ": no exception: " #x); } while (0)

inline int run_tests() {
    int failed = 0;
    for (const Test& t : tests()) {
        try { t.body(); std::printf("ok    %s\n", t.name); }
        catch (const std::exception& e) { ++failed; std::printf("FAIL  %s\n      %s\n", t.name, e.what()); }
    }
    std::printf("%zu tests, %d failed\n", tests().size(), failed);
    return failed ? 1 : 0;
}
