#include "campusroute/storage/sqlite.hpp"

#include "sqlite3.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace campusroute::storage::detail {

struct connection_state {
    sqlite3* handle{};
    std::string path;

    ~connection_state() {
        if (handle != nullptr) {
            sqlite3_close_v2(handle);
        }
    }
};

[[nodiscard]] std::string path_to_utf8(const std::filesystem::path& path) {
    const std::u8string utf8 = path.u8string();
    std::string result;
    result.reserve(utf8.size());
    for (const char8_t character : utf8) {
        result.push_back(static_cast<char>(character));
    }
    return result;
}

[[nodiscard]] std::string sqlite_message(sqlite3* handle, int code) {
    if (handle != nullptr) {
        const char* text = sqlite3_errmsg(handle);
        if (text != nullptr && *text != '\0') {
            return text;
        }
    }
    return std::format("sqlite error code {}", code);
}

[[nodiscard]] StorageError database_error(sqlite3* handle, storage_error_code code) {
    return StorageError{
        .code = code,
        .sqlite_code = handle != nullptr ? sqlite3_extended_errcode(handle) : 0,
        .message = sqlite_message(handle, 0),
    };
}

[[nodiscard]] std::expected<void, StorageError> statement_invalid() {
    return std::unexpected(StorageError{
        .code = storage_error_code::step_failed,
        .sqlite_code = 0,
        .message = "statement is not valid",
    });
}

[[nodiscard]] std::expected<void, StorageError> invalid_index(std::size_t index) {
    return std::unexpected(StorageError{
        .code = storage_error_code::invalid_value,
        .sqlite_code = 0,
        .message = std::format("SQLite parameter index {} is out of range", index),
    });
}

}  // namespace campusroute::storage::detail

namespace campusroute::storage {

std::expected<Database, StorageError> Database::open(const std::filesystem::path& path, open_mode mode) {
    int flags = SQLITE_OPEN_READONLY;
    switch (mode) {
        case open_mode::read_only:
            flags = SQLITE_OPEN_READONLY;
            break;
        case open_mode::read_write:
            flags = SQLITE_OPEN_READWRITE;
            break;
        case open_mode::create:
            flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE;
            break;
    }

    const std::string utf8_path = detail::path_to_utf8(path);
    sqlite3* handle = nullptr;
    const int code = sqlite3_open_v2(utf8_path.c_str(), &handle, flags, nullptr);
    if (code != SQLITE_OK) {
        std::string message = detail::sqlite_message(handle, code);
        if (handle != nullptr) {
            sqlite3_close_v2(handle);
        }
        return std::unexpected(StorageError{
            .code = storage_error_code::open_failed,
            .sqlite_code = code,
            .message = std::move(message),
        });
    }

    auto state = std::make_shared<detail::connection_state>();
    state->handle = handle;
    state->path = utf8_path;
    return Database{std::move(state)};
}

Database::Database(std::shared_ptr<detail::connection_state> state) noexcept : state_{std::move(state)} {}

bool Database::is_open() const noexcept {
    return state_ != nullptr && state_->handle != nullptr;
}

std::string_view Database::path() const noexcept {
    return state_ != nullptr ? std::string_view{state_->path} : std::string_view{};
}

std::string_view Database::library_version() const noexcept {
    return std::string_view{sqlite3_libversion()};
}

std::int64_t Database::changes() const noexcept {
    return state_ != nullptr ? static_cast<std::int64_t>(sqlite3_changes(state_->handle)) : 0;
}

std::expected<Statement, StorageError> Database::prepare(std::string_view sql) const {
    if (state_ == nullptr) {
        return std::unexpected(StorageError{
            .code = storage_error_code::prepare_failed,
            .sqlite_code = 0,
            .message = "database is not open",
        });
    }
    if (sql.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return std::unexpected(StorageError{
            .code = storage_error_code::invalid_value,
            .sqlite_code = 0,
            .message = "SQL text is too large for sqlite3_prepare_v2",
        });
    }

    sqlite3_stmt* statement = nullptr;
    const int code = sqlite3_prepare_v2(state_->handle, sql.data(), static_cast<int>(sql.size()), &statement, nullptr);
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::prepare_failed));
    }
    return Statement{state_, statement};
}

std::expected<void, StorageError> Database::execute(std::string_view sql) const {
    if (state_ == nullptr) {
        return std::unexpected(StorageError{
            .code = storage_error_code::execute_failed,
            .sqlite_code = 0,
            .message = "database is not open",
        });
    }

    std::string text{sql};
    char* error = nullptr;
    const int code = sqlite3_exec(state_->handle, text.c_str(), nullptr, nullptr, &error);
    if (code != SQLITE_OK) {
        std::string message = error != nullptr ? std::string{error} : detail::sqlite_message(state_->handle, code);
        if (error != nullptr) {
            sqlite3_free(error);
        }
        return std::unexpected(StorageError{
            .code = storage_error_code::execute_failed,
            .sqlite_code = code,
            .message = std::move(message),
        });
    }
    return {};
}

Statement::Statement(std::shared_ptr<detail::connection_state> state, sqlite3_stmt* statement)
    : state_{std::move(state)}, statement_{statement} {
    build_columns();
}

Statement::Statement(Statement&& other) noexcept
    : state_{std::move(other.state_)},
      statement_{std::exchange(other.statement_, nullptr)},
      columns_{std::move(other.columns_)} {}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (statement_ != nullptr) {
            sqlite3_finalize(statement_);
        }
        state_ = std::move(other.state_);
        statement_ = std::exchange(other.statement_, nullptr);
        columns_ = std::move(other.columns_);
    }
    return *this;
}

Statement::~Statement() {
    if (statement_ != nullptr) {
        sqlite3_finalize(statement_);
    }
}

void Statement::build_columns() {
    columns_.clear();
    if (statement_ == nullptr) {
        return;
    }

    const int count = sqlite3_column_count(statement_);
    columns_.reserve(static_cast<std::size_t>(count > 0 ? count : 0));
    for (int index = 0; index < count; ++index) {
        const char* name = sqlite3_column_name(statement_, index);
        if (name != nullptr) {
            columns_.push_back({.name = std::string_view{name}, .index = static_cast<std::size_t>(index)});
        }
    }

    std::ranges::sort(columns_, std::less<>{}, &column_entry::name);
    columns_.erase(std::unique(columns_.begin(), columns_.end(),
                               [](const column_entry& left, const column_entry& right) {
                                   return left.name == right.name;
                               }),
                   columns_.end());
}

bool Statement::valid() const noexcept {
    return statement_ != nullptr;
}

std::size_t Statement::column_count() const noexcept {
    return statement_ != nullptr ? static_cast<std::size_t>(sqlite3_column_count(statement_)) : 0;
}

std::string_view Statement::column_name(std::size_t index) const noexcept {
    if (statement_ == nullptr || index > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return {};
    }
    const char* name = sqlite3_column_name(statement_, static_cast<int>(index));
    return name != nullptr ? std::string_view{name} : std::string_view{};
}

std::optional<std::size_t> Statement::find_column(std::string_view name) const noexcept {
    const auto found = std::ranges::lower_bound(columns_, name, std::less<>{},
                                                [](const column_entry& entry) noexcept -> std::string_view {
                                                    return entry.name;
                                                });
    if (found == columns_.end() || found->name != name) {
        return std::nullopt;
    }
    return found->index;
}

std::expected<bool, StorageError> Statement::step() {
    if (statement_ == nullptr) {
        return std::unexpected(StorageError{
            .code = storage_error_code::step_failed,
            .sqlite_code = 0,
            .message = "statement is not valid",
        });
    }

    const int code = sqlite3_step(statement_);
    if (code == SQLITE_ROW) {
        return true;
    }
    if (code == SQLITE_DONE) {
        return false;
    }
    return std::unexpected(detail::database_error(state_->handle, storage_error_code::step_failed));
}

std::expected<void, StorageError> Statement::reset() {
    if (statement_ == nullptr) {
        return detail::statement_invalid();
    }
    const int code = sqlite3_reset(statement_);
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::step_failed));
    }
    return {};
}

Row Statement::row() const noexcept {
    return Row{*this};
}

bool Statement::is_null(std::size_t index) const noexcept {
    return statement_ == nullptr || sqlite3_column_type(statement_, static_cast<int>(index)) == SQLITE_NULL;
}

std::optional<std::string_view> Statement::text(std::size_t index) const noexcept {
    if (is_null(index)) {
        return std::nullopt;
    }
    const auto* data = sqlite3_column_text(statement_, static_cast<int>(index));
    if (data == nullptr) {
        return std::nullopt;
    }
    const int bytes = sqlite3_column_bytes(statement_, static_cast<int>(index));
    return std::string_view{reinterpret_cast<const char*>(data), static_cast<std::size_t>(bytes > 0 ? bytes : 0)};
}

std::optional<std::int64_t> Statement::integer(std::size_t index) const noexcept {
    if (is_null(index)) {
        return std::nullopt;
    }
    return static_cast<std::int64_t>(sqlite3_column_int64(statement_, static_cast<int>(index)));
}

std::optional<double> Statement::real(std::size_t index) const noexcept {
    if (is_null(index)) {
        return std::nullopt;
    }
    return sqlite3_column_double(statement_, static_cast<int>(index));
}

std::optional<bool> Statement::boolean(std::size_t index) const noexcept {
    const auto value = integer(index);
    if (!value) {
        return std::nullopt;
    }
    return *value != 0;
}

std::expected<void, StorageError> Statement::bind_text(std::size_t index, std::string_view value) {
    if (statement_ == nullptr) {
        return detail::statement_invalid();
    }
    if (index == 0 || index > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return detail::invalid_index(index);
    }
    const char* data = value.data() != nullptr ? value.data() : "";
    const int code = sqlite3_bind_text(statement_, static_cast<int>(index), data, static_cast<int>(value.size()),
                                       SQLITE_TRANSIENT);
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::invalid_value));
    }
    return {};
}

std::expected<void, StorageError> Statement::bind_integer(std::size_t index, std::int64_t value) {
    if (statement_ == nullptr) {
        return detail::statement_invalid();
    }
    if (index == 0 || index > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return detail::invalid_index(index);
    }
    const int code = sqlite3_bind_int64(statement_, static_cast<int>(index), static_cast<sqlite3_int64>(value));
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::invalid_value));
    }
    return {};
}

std::expected<void, StorageError> Statement::bind_real(std::size_t index, double value) {
    if (statement_ == nullptr) {
        return detail::statement_invalid();
    }
    if (index == 0 || index > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return detail::invalid_index(index);
    }
    const int code = sqlite3_bind_double(statement_, static_cast<int>(index), value);
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::invalid_value));
    }
    return {};
}

std::expected<void, StorageError> Statement::bind_null(std::size_t index) {
    if (statement_ == nullptr) {
        return detail::statement_invalid();
    }
    if (index == 0 || index > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        return detail::invalid_index(index);
    }
    const int code = sqlite3_bind_null(statement_, static_cast<int>(index));
    if (code != SQLITE_OK) {
        return std::unexpected(detail::database_error(state_->handle, storage_error_code::invalid_value));
    }
    return {};
}

std::size_t Row::column_index(std::string_view column) const {
    const auto index = statement_->find_column(column);
    if (!index) {
        throw std::logic_error{std::format("result set has no column '{}'", column)};
    }
    return *index;
}

std::optional<std::string_view> Row::text(std::string_view column) const {
    return statement_->text(column_index(column));
}

std::optional<std::int64_t> Row::integer(std::string_view column) const {
    return statement_->integer(column_index(column));
}

std::optional<double> Row::real(std::string_view column) const {
    return statement_->real(column_index(column));
}

std::optional<bool> Row::boolean(std::string_view column) const {
    return statement_->boolean(column_index(column));
}

bool Row::is_null(std::string_view column) const {
    return statement_->is_null(column_index(column));
}

}  // namespace campusroute::storage
