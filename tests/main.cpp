#include "harness.hpp"

int main() {
  const auto& tests = plttest::registry();
  for (const auto& t : tests) {
    std::cout << "[ RUN  ] " << t.name << "\n";
    t.fn();
    std::cout << "[  OK  ] " << t.name << "\n";
  }
  std::cout << "\nAll " << tests.size() << " tests passed.\n";
  return 0;
}
