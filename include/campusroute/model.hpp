#pragma once

#include <optional>
#include <string>
#include <utility>

namespace campusroute {

// Travel modes are composable constraints; `fastest` is the zero/default mode.
// The search always minimizes travel time, so combinations such as
// step_free | weather_protected keep both hard filters and still pick the
// fastest eligible path.
enum class TravelMode : unsigned char {
    fastest = 0,
    step_free = 1U << 0U,
    weather_protected = 1U << 1U,
};

[[nodiscard]] constexpr TravelMode operator|(TravelMode left, TravelMode right) noexcept {
    return static_cast<TravelMode>(std::to_underlying(left) | std::to_underlying(right));
}

[[nodiscard]] constexpr bool has_mode(TravelMode modes, TravelMode flag) noexcept {
    return (std::to_underlying(modes) & std::to_underlying(flag)) != 0U;
}
enum class ConnectionKind { corridor, outdoor_path, ramp, stairs, elevator, passage };
enum class Availability { unknown, open, closed };

// Floor labels belong to each building; matching labels do not imply equal elevation.
struct Location {
    std::string id;
    std::string building;
    std::string floor_label;
    std::optional<double> x_m;
    std::optional<double> y_m;
    std::optional<double> elevation_m;
};

// Connections are directed. Unknown accessibility must remain distinguishable from false.
struct Connection {
    std::string id;
    std::string from_id;
    std::string to_id;
    ConnectionKind kind{ConnectionKind::corridor};
    std::optional<double> distance_m;
    std::optional<double> travel_time_s;
    std::optional<bool> step_free;
    std::optional<double> sheltered_fraction;
    Availability availability{Availability::unknown};
    std::string access_requirement;
    std::string source_id;
};

}  // namespace campusroute
