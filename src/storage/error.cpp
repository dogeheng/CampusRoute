#include "campusroute/storage/error.hpp"

#include <format>

namespace campusroute::storage {

std::string format_error(const StorageError& error) {
    if (error.sqlite_code != 0) {
        return std::format("{}: {} (sqlite code {})", to_string(error.code), error.message, error.sqlite_code);
    }
    return std::format("{}: {}", to_string(error.code), error.message);
}

}  // namespace campusroute::storage
