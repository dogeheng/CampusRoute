#pragma once

#include "campusroute/model.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace campusroute::graph {

enum class Severity : std::uint8_t { info = 0, warning = 1, error = 2 };

// Ordered by increasing importance: the numeric values index the tables below.
enum class IssueCode : std::uint8_t {
    // Errors: the records cannot be turned into a trustworthy graph.
    empty_identifier = 0,
    duplicate_location,
    duplicate_connection,
    unknown_endpoint,
    self_loop,
    missing_building,
    missing_floor_label,
    negative_distance,
    negative_travel_time,
    invalid_sheltered_fraction,
    step_free_contradiction,

    // Warnings: the graph is usable, but a route policy may reject or misjudge
    // these records until they are checked in the field.
    questionable_step_free,
    asymmetric_connection,
    isolated_location,

    // Information: coverage notes that do not stop a build.
    unknown_availability,
    unknown_step_free,
    missing_cost,
    closed_connection,
};

// Keep the last enumerator last; the name table is sized from it.
inline constexpr std::size_t issue_code_count = std::to_underlying(IssueCode::closed_connection) + 1;

[[nodiscard]] constexpr std::string_view to_string(Severity severity) noexcept {
    constexpr std::array<std::string_view, 3> names{"info", "warning", "error"};
    const auto index = std::to_underlying(severity);
    return index < names.size() ? names[index] : std::string_view{"unknown"};
}

[[nodiscard]] constexpr std::string_view to_string(IssueCode code) noexcept {
    constexpr std::array<std::string_view, issue_code_count> names{
        "empty_identifier",
        "duplicate_location",
        "duplicate_connection",
        "unknown_endpoint",
        "self_loop",
        "missing_building",
        "missing_floor_label",
        "negative_distance",
        "negative_travel_time",
        "invalid_sheltered_fraction",
        "step_free_contradiction",
        "questionable_step_free",
        "asymmetric_connection",
        "isolated_location",
        "unknown_availability",
        "unknown_step_free",
        "missing_cost",
        "closed_connection",
    };
    const auto index = std::to_underlying(code);
    return index < names.size() ? names[index] : std::string_view{"unknown"};
}

[[nodiscard]] constexpr Severity severity_of(IssueCode code) noexcept {
    switch (code) {
        case IssueCode::questionable_step_free:
        case IssueCode::asymmetric_connection:
        case IssueCode::isolated_location:
            return Severity::warning;
        case IssueCode::unknown_availability:
        case IssueCode::unknown_step_free:
        case IssueCode::missing_cost:
        case IssueCode::closed_connection:
            return Severity::info;
        default:
            return Severity::error;
    }
}

// One finding about one record. `subject` is the location or connection id the
// finding is about, and is empty for a finding about the whole network.
struct Issue {
    IssueCode code{IssueCode::empty_identifier};
    std::string subject;
    std::string message;

    [[nodiscard]] constexpr Severity severity() const noexcept { return severity_of(code); }
};

// Collector for validation findings, with per-severity counts kept up to date.
class ValidationReport {
public:
    void add(Issue issue) {
        ++counts_[std::to_underlying(issue.severity())];
        issues_.push_back(std::move(issue));
    }

    [[nodiscard]] bool empty() const noexcept { return issues_.empty(); }
    [[nodiscard]] bool has_errors() const noexcept { return count(Severity::error) != 0; }
    [[nodiscard]] std::size_t count(Severity severity) const noexcept { return counts_[std::to_underlying(severity)]; }
    [[nodiscard]] std::span<const Issue> issues() const noexcept { return issues_; }

    // A lazy view over the findings of one severity. The report must outlive it.
    [[nodiscard]] auto issues_with(Severity severity) const {
        return issues_ | std::views::filter([severity](const Issue& issue) { return issue.severity() == severity; });
    }

    // For example "3 issues: 2 errors, 1 warning".
    [[nodiscard]] std::string summary() const;

private:
    std::vector<Issue> issues_;
    std::array<std::size_t, 3> counts_{};
};

// Checks domain records before they become a Graph. Endpoint lookups and
// duplicate detection are done against the ids as written, so the caller sees
// the same record that would be rejected by the builder.
[[nodiscard]] ValidationReport validate_records(std::span<const Location> locations,
                                                std::span<const Connection> connections);

// Human-readable rendering, one finding per line.
[[nodiscard]] std::string format_report(const ValidationReport& report);

}  // namespace campusroute::graph
