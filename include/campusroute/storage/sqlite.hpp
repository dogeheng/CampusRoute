#pragma once

#include "campusroute/storage/error.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// Opaque SQLite handles; sqlite3.h completes these types in the implementation.
struct sqlite3;
struct sqlite3_stmt;

namespace campusroute::storage {

enum class open_mode : std::uint8_t { read_only, read_write, create };

namespace detail {
struct connection_state;
}  // namespace detail

class Database;
class Row;

// Values that can be bound to a SQLite parameter. The concept keeps the
// overload set small and gives a compiler diagnostic at the call site.
template <class T>
concept bindable_value =
    std::same_as<std::remove_cvref_t<T>, std::nullptr_t> ||
    std::integral<std::remove_cvref_t<T>> ||
    std::floating_point<std::remove_cvref_t<T>> ||
    std::convertible_to<T, std::string_view>;

// A prepared statement. Destruction finalizes the SQLite statement. Column
// names are indexed in a flat, sorted vector: results have a handful of
// columns, so a contiguous binary search beats a node-based map on both lookup
// time and allocation. (std::flat_map would be the standard spelling, but the
// MSVC 14.44 standard library does not provide it yet.)
class Statement {
public:
    Statement(Statement&&) noexcept;
    Statement& operator=(Statement&&) noexcept;
    ~Statement();
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    [[nodiscard]] bool valid() const noexcept;
    [[nodiscard]] std::size_t column_count() const noexcept;
    [[nodiscard]] std::string_view column_name(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<std::size_t> find_column(std::string_view name) const noexcept;

    [[nodiscard]] std::expected<bool, StorageError> step();
    [[nodiscard]] std::expected<void, StorageError> reset();
    [[nodiscard]] Row row() const noexcept;

    [[nodiscard]] std::optional<std::string_view> text(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<std::int64_t> integer(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<double> real(std::size_t index) const noexcept;
    [[nodiscard]] std::optional<bool> boolean(std::size_t index) const noexcept;
    [[nodiscard]] bool is_null(std::size_t index) const noexcept;

    template <bindable_value T>
    [[nodiscard]] std::expected<void, StorageError> bind(std::size_t index, T&& value) {
        using value_type = std::remove_cvref_t<T>;
        if constexpr (std::same_as<value_type, std::nullptr_t>) {
            return bind_null(index);
        } else if constexpr (std::integral<value_type>) {
            return bind_integer(index, static_cast<std::int64_t>(value));
        } else if constexpr (std::floating_point<value_type>) {
            return bind_real(index, static_cast<double>(value));
        } else {
            return bind_text(index, std::string_view{value});
        }
    }

private:
    friend class Database;
    friend class Row;

    Statement(std::shared_ptr<detail::connection_state> state, sqlite3_stmt* statement);
    void build_columns();

    struct column_entry {
        std::string_view name;
        std::size_t index;
    };

    [[nodiscard]] std::expected<void, StorageError> bind_text(std::size_t index, std::string_view value);
    [[nodiscard]] std::expected<void, StorageError> bind_integer(std::size_t index, std::int64_t value);
    [[nodiscard]] std::expected<void, StorageError> bind_real(std::size_t index, double value);
    [[nodiscard]] std::expected<void, StorageError> bind_null(std::size_t index);

    std::shared_ptr<detail::connection_state> state_;
    sqlite3_stmt* statement_{};
    std::vector<column_entry> columns_;
};

// A by-name view of the current row of a Statement. The Row borrows the
// statement; consume it before the next step/reset or before the statement
// is destroyed. Missing column names are a programming error and throw
// std::logic_error; SQL NULL is represented by std::nullopt.
class Row {
public:
    [[nodiscard]] std::optional<std::string_view> text(std::string_view column) const;
    [[nodiscard]] std::optional<std::int64_t> integer(std::string_view column) const;
    [[nodiscard]] std::optional<double> real(std::string_view column) const;
    [[nodiscard]] std::optional<bool> boolean(std::string_view column) const;
    [[nodiscard]] bool is_null(std::string_view column) const;
    [[nodiscard]] std::size_t column_index(std::string_view column) const;

private:
    friend class Statement;
    explicit Row(const Statement& statement) noexcept : statement_{&statement} {}

    const Statement* statement_{};
};

// An open SQLite connection. Move-only, owned by shared connection state so a
// Statement can safely outlive the Database object that created it.
class Database {
public:
    Database(Database&&) noexcept = default;
    Database& operator=(Database&&) noexcept = default;
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    ~Database() = default;

    [[nodiscard]] static std::expected<Database, StorageError> open(
        const std::filesystem::path& path, open_mode mode = open_mode::read_only);

    [[nodiscard]] bool is_open() const noexcept;
    [[nodiscard]] std::string_view path() const noexcept;
    [[nodiscard]] std::string_view library_version() const noexcept;
    [[nodiscard]] std::int64_t changes() const noexcept;

    [[nodiscard]] std::expected<Statement, StorageError> prepare(std::string_view sql) const;
    [[nodiscard]] std::expected<void, StorageError> execute(std::string_view sql) const;

private:
    friend class Statement;
    explicit Database(std::shared_ptr<detail::connection_state> state) noexcept;

    std::shared_ptr<detail::connection_state> state_;
};

}  // namespace campusroute::storage
