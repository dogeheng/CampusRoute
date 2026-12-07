#include "support/test_framework.hpp"

#include <cstdio>
#include <exception>

int main() {
    const std::vector<testing::test_case>& tests = testing::registry();
    std::size_t failures = 0;

    for (const testing::test_case& test : tests) {
        const int length = static_cast<int>(test.name.size());
        try {
            test.body();
            std::printf("[ ok ] %.*s\n", length, test.name.data());
        } catch (const std::exception& error) {
            ++failures;
            std::printf("[fail] %.*s\n       %s\n", length, test.name.data(), error.what());
        } catch (...) {
            ++failures;
            std::printf("[fail] %.*s\n       unknown exception\n", length, test.name.data());
        }
    }

    std::printf("\n%zu test(s), %zu failure(s)\n", tests.size(), failures);
    return failures == 0 ? 0 : 1;
}
