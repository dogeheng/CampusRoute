#include "campusroute/graph/validation.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace campusroute::graph {
namespace {

struct string_hash {
    [[nodiscard]] std::size_t operator()(std::string_view text) const noexcept {
        return std::hash<std::string_view>{}(text);
    }
};

struct pair_hash {
    [[nodiscard]] std::size_t operator()(const std::pair<std::string_view, std::string_view>& pair) const noexcept {
        const std::size_t first = std::hash<std::string_view>{}(pair.first);
        const std::size_t second = std::hash<std::string_view>{}(pair.second);
        return first ^ (second + 0x9e3779b97f4a7c15ULL + (first << 6) + (first >> 2));
    }
};

using index_by_id = std::unordered_map<std::string_view, std::size_t, string_hash, std::equal_to<>>;
using id_set = std::unordered_set<std::string_view, string_hash, std::equal_to<>>;
using endpoint_pair = std::pair<std::string_view, std::string_view>;
using endpoint_set = std::unordered_set<endpoint_pair, pair_hash>;

[[nodiscard]] std::string quote(std::string_view text) {
    return std::format("\"{}\"", text);
}

[[nodiscard]] std::string describe_endpoint(std::string_view role, std::string_view id) {
    return std::format("{} {}", role, id.empty() ? std::string{"<empty>"} : quote(id));
}

}  // namespace

ValidationReport validate_records(std::span<const Location> locations, std::span<const Connection> connections) {
    ValidationReport report;

    // --- locations --------------------------------------------------------
    index_by_id location_index;
    location_index.reserve(locations.size());

    for (std::size_t index = 0; index < locations.size(); ++index) {
        const Location& location = locations[index];

        if (location.id.empty()) {
            report.add(Issue{.code = IssueCode::empty_identifier,
                             .subject = {},
                             .message = std::format("location at index {} has an empty id", index)});
        } else if (const auto [position, inserted] = location_index.try_emplace(location.id, index); !inserted) {
            report.add(Issue{.code = IssueCode::duplicate_location,
                             .subject = location.id,
                             .message = std::format("location id {} is defined more than once", quote(location.id))});
        }

        if (location.building.empty()) {
            report.add(Issue{.code = IssueCode::missing_building,
                             .subject = location.id,
                             .message = std::format("location {} has no building", quote(location.id))});
        }

        if (location.floor_label.empty()) {
            report.add(Issue{.code = IssueCode::missing_floor_label,
                             .subject = location.id,
                             .message = std::format("location {} has no floor label", quote(location.id))});
        }
    }

    // --- connections ------------------------------------------------------
    id_set connection_ids;
    connection_ids.reserve(connections.size());
    endpoint_set directed_pairs;
    directed_pairs.reserve(connections.size());

    for (std::size_t index = 0; index < connections.size(); ++index) {
        const Connection& edge = connections[index];

        if (edge.id.empty()) {
            report.add(Issue{.code = IssueCode::empty_identifier,
                             .subject = {},
                             .message = std::format("connection at index {} has an empty id", index)});
        } else if (!connection_ids.insert(edge.id).second) {
            report.add(Issue{.code = IssueCode::duplicate_connection,
                             .subject = edge.id,
                             .message = std::format("connection id {} is defined more than once", quote(edge.id))});
        }

        if (!edge.from_id.empty() && !edge.to_id.empty()) {
            directed_pairs.emplace(edge.from_id, edge.to_id);
        }

        const bool from_known = location_index.contains(edge.from_id);
        const bool to_known = location_index.contains(edge.to_id);

        if (!from_known) {
            report.add(Issue{.code = IssueCode::unknown_endpoint,
                             .subject = edge.id,
                             .message = std::format("connection {} has unknown {}", quote(edge.id),
                                                    describe_endpoint("from_id", edge.from_id))});
        }
        if (!to_known) {
            report.add(Issue{.code = IssueCode::unknown_endpoint,
                             .subject = edge.id,
                             .message = std::format("connection {} has unknown {}", quote(edge.id),
                                                    describe_endpoint("to_id", edge.to_id))});
        }

        if (from_known && to_known && edge.from_id == edge.to_id) {
            report.add(Issue{.code = IssueCode::self_loop,
                             .subject = edge.id,
                             .message = std::format("connection {} connects location {} to itself", quote(edge.id),
                                                    quote(edge.from_id))});
        }

        if (edge.distance_m.has_value() && *edge.distance_m < 0.0) {
            report.add(Issue{.code = IssueCode::negative_distance,
                             .subject = edge.id,
                             .message = std::format("connection {} has a negative distance_m ({})", quote(edge.id),
                                                    *edge.distance_m)});
        }

        if (edge.travel_time_s.has_value() && *edge.travel_time_s < 0.0) {
            report.add(Issue{.code = IssueCode::negative_travel_time,
                             .subject = edge.id,
                             .message = std::format("connection {} has a negative travel_time_s ({})", quote(edge.id),
                                                    *edge.travel_time_s)});
        }

        if (edge.sheltered_fraction.has_value() &&
            (*edge.sheltered_fraction < 0.0 || *edge.sheltered_fraction > 1.0)) {
            report.add(Issue{.code = IssueCode::invalid_sheltered_fraction,
                             .subject = edge.id,
                             .message = std::format("connection {} has sheltered_fraction {} outside [0, 1]",
                                                    quote(edge.id), *edge.sheltered_fraction)});
        }

        if (edge.kind == ConnectionKind::stairs && edge.step_free == true) {
            report.add(Issue{.code = IssueCode::step_free_contradiction,
                             .subject = edge.id,
                             .message = std::format("stairs connection {} is marked step_free = true", quote(edge.id))});
        }

        if (edge.kind == ConnectionKind::elevator && edge.step_free == false) {
            report.add(Issue{.code = IssueCode::questionable_step_free,
                             .subject = edge.id,
                             .message = std::format("elevator connection {} is marked step_free = false", quote(edge.id))});
        }

        if (edge.availability == Availability::unknown) {
            report.add(Issue{.code = IssueCode::unknown_availability,
                             .subject = edge.id,
                             .message = std::format("connection {} has unknown availability", quote(edge.id))});
        }

        if (edge.availability == Availability::closed) {
            report.add(Issue{.code = IssueCode::closed_connection,
                             .subject = edge.id,
                             .message = std::format("connection {} is closed", quote(edge.id))});
        }

        if (!edge.step_free.has_value()) {
            report.add(Issue{.code = IssueCode::unknown_step_free,
                             .subject = edge.id,
                             .message = std::format("connection {} has unknown step_free", quote(edge.id))});
        }

        if (!edge.distance_m.has_value() && !edge.travel_time_s.has_value()) {
            report.add(Issue{.code = IssueCode::missing_cost,
                             .subject = edge.id,
                             .message = std::format("connection {} has neither travel_time_s nor distance_m", quote(edge.id))});
        }
    }

    // --- direction coverage ----------------------------------------------
    for (const Connection& edge : connections) {
        if (!location_index.contains(edge.from_id) || !location_index.contains(edge.to_id)) {
            continue;
        }
        if (!directed_pairs.contains(endpoint_pair{edge.to_id, edge.from_id})) {
            report.add(Issue{.code = IssueCode::asymmetric_connection,
                             .subject = edge.id,
                             .message = std::format("connection {} -> {} has no reverse connection", quote(edge.from_id),
                                                    quote(edge.to_id))});
        }
    }

    // --- unused locations -------------------------------------------------
    std::vector<bool> referenced(locations.size(), false);
    for (const Connection& edge : connections) {
        if (const auto found = location_index.find(edge.from_id); found != location_index.end()) {
            referenced[found->second] = true;
        }
        if (const auto found = location_index.find(edge.to_id); found != location_index.end()) {
            referenced[found->second] = true;
        }
    }

    for (std::size_t index = 0; index < locations.size(); ++index) {
        if (!referenced[index] && !locations[index].id.empty()) {
            report.add(Issue{.code = IssueCode::isolated_location,
                             .subject = locations[index].id,
                             .message = std::format("location {} appears in no connection", quote(locations[index].id))});
        }
    }

    return report;
}

std::string ValidationReport::summary() const {
    if (issues_.empty()) {
        return "no issues";
    }

    std::string text = std::format("{} issue{}", issues_.size(), issues_.size() == 1 ? "" : "s");
    bool first = true;
    const auto append = [&](std::size_t number, std::string_view label) {
        if (number == 0) {
            return;
        }
        text += std::format("{}{} {}{}", first ? ": " : ", ", number, label, number == 1 ? "" : "s");
        first = false;
    };

    append(count(Severity::error), "error");
    append(count(Severity::warning), "warning");
    append(count(Severity::info), "info");
    return text;
}

std::string format_report(const ValidationReport& report) {
    std::string text = report.summary();
    for (const Issue& issue : report.issues()) {
        text += std::format("\n[{:<7}] {:<26} {}", to_string(issue.severity()), to_string(issue.code), issue.message);
    }
    return text;
}

}  // namespace campusroute::graph
