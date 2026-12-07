#pragma once

#include "campusroute/graph/graph.hpp"
#include "campusroute/graph/validation.hpp"

#include <concepts>
#include <cstddef>
#include <expected>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace campusroute::graph {

// Collects domain records, validates them with validate_records(), and only
// produces a Graph when there are no errors. Recording is order independent:
// connections may be added before the locations they reference.
class GraphBuilder {
public:
    GraphBuilder() = default;

    void add_location(Location location) { locations_.push_back(std::move(location)); }
    void add_connection(Connection connection) { connections_.push_back(std::move(connection)); }

    template <std::ranges::input_range Records>
        requires std::convertible_to<std::ranges::range_reference_t<Records>, Location>
    void add_locations(Records&& records) {
        for (auto&& record : records) {
            add_location(std::forward<decltype(record)>(record));
        }
    }

    template <std::ranges::input_range Records>
        requires std::convertible_to<std::ranges::range_reference_t<Records>, Connection>
    void add_connections(Records&& records) {
        for (auto&& record : records) {
            add_connection(std::forward<decltype(record)>(record));
        }
    }

    [[nodiscard]] std::span<const Location> locations() const noexcept { return locations_; }
    [[nodiscard]] std::span<const Connection> connections() const noexcept { return connections_; }
    [[nodiscard]] std::size_t location_count() const noexcept { return locations_.size(); }
    [[nodiscard]] std::size_t connection_count() const noexcept { return connections_.size(); }

    // Does not modify the builder, so a caller can inspect findings, fix the
    // input, and try again.
    [[nodiscard]] ValidationReport validate() const { return validate_records(locations_, connections_); }

    // Returns the validation report instead of a graph when any error is found.
    // The builder stays reusable; it is not consumed.
    [[nodiscard]] std::expected<Graph, ValidationReport> build() const;

private:
    std::vector<Location> locations_;
    std::vector<Connection> connections_;
};

// Convenience factory for data that is already in memory.
[[nodiscard]] std::expected<Graph, ValidationReport> make_graph(std::vector<Location> locations,
                                                                std::vector<Connection> connections);

}  // namespace campusroute::graph
