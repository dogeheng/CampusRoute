#pragma once

#include <optional>
#include <string>

namespace campusroute {

enum class TravelMode { fastest, step_free, weather_protected };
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
