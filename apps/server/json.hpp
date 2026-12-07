#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace campusroute::server {

// Returns `text` as a quoted JSON string. Quotes, backslashes and every
// control character below U+0020 are escaped; other bytes (UTF-8) pass through.
[[nodiscard]] std::string json_quote(std::string_view text);

// Shortest round-trip representation of a finite double; non-finite values
// have no JSON spelling and become null.
[[nodiscard]] std::string json_number(double value);

// A minimal streaming JSON writer. Commas are inserted automatically; inside an
// object call key() before each value. Misuse is not diagnosed.
class JsonWriter {
public:
    JsonWriter& begin_object();
    JsonWriter& end_object();
    JsonWriter& begin_array();
    JsonWriter& end_array();
    JsonWriter& key(std::string_view name);

    JsonWriter& string(std::string_view value);
    JsonWriter& number(double value);
    JsonWriter& integer(std::uint64_t value);
    JsonWriter& boolean(bool value);
    JsonWriter& null();

    JsonWriter& optional_string(const std::optional<std::string>& value);
    JsonWriter& optional_number(const std::optional<double>& value);
    JsonWriter& optional_boolean(const std::optional<bool>& value);

    [[nodiscard]] const std::string& str() const noexcept { return out_; }

private:
    void before_value();

    std::string out_;
    std::vector<bool> first_;  // one entry per open container
    bool after_key_{};
};

}  // namespace campusroute::server
