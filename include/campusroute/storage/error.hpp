#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace campusroute::storage {

// Failure classes are data, not control flow: every fallible storage
// operation returns this code inside std::expected.
enum class storage_error_code : std::uint8_t {
    open_failed = 0,
    prepare_failed,
    step_failed,
    execute_failed,
    schema_missing,
    invalid_value,
    graph_invalid,
};

inline constexpr std::size_t storage_error_code_count =
    std::to_underlying(storage_error_code::graph_invalid) + 1;

[[nodiscard]] constexpr std::string_view to_string(storage_error_code code) noexcept {
    constexpr std::array<std::string_view, storage_error_code_count> names{
        "open_failed",
        "prepare_failed",
        "step_failed",
        "execute_failed",
        "schema_missing",
        "invalid_value",
        "graph_invalid",
    };
    const auto index = std::to_underlying(code);
    return index < names.size() ? names[index] : std::string_view{"unknown"};
}

struct StorageError {
    storage_error_code code{storage_error_code::open_failed};
    int sqlite_code{};
    std::string message;

    [[nodiscard]] constexpr std::string_view code_name() const noexcept { return to_string(code); }
};

// One-line rendering used by the CLI and tests.
[[nodiscard]] std::string format_error(const StorageError& error);

}  // namespace campusroute::storage
