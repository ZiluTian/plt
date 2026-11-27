#pragma once
// Minimal self-contained test harness (no external dependencies).
#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

namespace plttest {

struct TestCase { std::string name; std::function<void()> fn; };

inline std::vector<TestCase>& registry() {
  static std::vector<TestCase> v;
  return v;
}

struct Registrar {
  Registrar(std::string name, std::function<void()> fn) {
    registry().push_back({std::move(name), std::move(fn)});
  }
};

}  // namespace plttest

#define PLT_CHECK(cond)                                                       \
  do {                                                                        \
    if (!(cond)) {                                                            \
      std::cerr << "CHECK failed: " #cond " (" << __FILE__ << ":"             \
                << __LINE__ << ")\n";                                         \
      std::abort();                                                           \
    }                                                                         \
  } while (0)

#define PLT_CHECK_EQ(a, b)                                                    \
  do {                                                                        \
    auto va_ = (a);                                                           \
    auto vb_ = (b);                                                           \
    if (!(va_ == vb_)) {                                                      \
      std::cerr << "CHECK_EQ failed: " #a " == " #b "  (" << va_ << " vs "    \
                << vb_ << ") at " << __FILE__ << ":" << __LINE__ << "\n";     \
      std::abort();                                                           \
    }                                                                         \
  } while (0)

#define PLT_CHECK_NEAR(a, b, tol)                                             \
  do {                                                                        \
    double da_ = static_cast<double>(a);                                      \
    double db_ = static_cast<double>(b);                                      \
    if (!(std::abs(da_ - db_) <= (tol))) {                                    \
      std::cerr << "CHECK_NEAR failed: " #a " ~= " #b "  (" << da_            \
                << " vs " << db_ << ", tol " << (tol) << ") at " << __FILE__  \
                << ":" << __LINE__ << "\n";                                   \
      std::abort();                                                           \
    }                                                                         \
  } while (0)

#define PLT_TEST(name)                                                        \
  static void name();                                                         \
  static ::plttest::Registrar reg_##name{#name, &name};                       \
  static void name()
