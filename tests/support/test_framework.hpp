#pragma once

// A deliberately small test harness: one translation unit registers tests, a
// second runs them. No external dependency is needed for these checks.

#include <exception>
#include <format>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace testing {

class failure : public std::exception {
public:
    explicit failure(std::string message) : message_{std::move(message)} {}

    [[nodiscard]] const char* what() const noexcept override { return message_.c_str(); }

private:
    std::string message_;
};

using test_body = void (*)();

struct test_case {
    std::string_view name;
    test_body body;
};

inline std::vector<test_case>& registry() {
    static std::vector<test_case> tests;
    return tests;
}

struct registrar {
    registrar(std::string_view name, test_body body) { registry().push_back(test_case{name, body}); }
};

template <class T>
[[nodiscard]] std::string describe(const T& value) {
    if constexpr (std::formattable<const T&, char>) {
        return std::format("{}", value);
    } else if constexpr (std::is_enum_v<T>) {
        return std::format("enum({})", std::to_underlying(value));
    } else {
        return "<value>";
    }
}

[[noreturn]] inline void fail(std::string message, const std::source_location& location) {
    throw failure{std::format("{}:{}: {}", location.file_name(), location.line(), message)};
}

inline void check(bool condition, std::string_view expression, const std::source_location& location) {
    if (!condition) {
        fail(std::format("CHECK({}) failed", expression), location);
    }
}

template <class Lhs, class Rhs>
void check_equal(const Lhs& lhs, const Rhs& rhs, std::string_view expression, const std::source_location& location) {
    if (lhs == rhs) {
        return;
    }
    fail(std::format("CHECK_EQ({}) failed: {} != {}", expression, describe(lhs), describe(rhs)), location);
}

}  // namespace testing

#define TEST(name)                                                                      \
    static void name();                                                                 \
    [[maybe_unused]] static const ::testing::registrar name##_registrar{#name, &name};  \
    static void name()

#define CHECK(expression) ::testing::check(static_cast<bool>(expression), #expression, std::source_location::current())

#define CHECK_EQ(lhs, rhs) \
    ::testing::check_equal((lhs), (rhs), #lhs " == " #rhs, std::source_location::current())
