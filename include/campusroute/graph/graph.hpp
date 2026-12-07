#pragma once

#include "campusroute/graph/ids.hpp"
#include "campusroute/model.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace campusroute::graph {

// The two endpoints of one directed connection, resolved to dense node ids.
struct EdgeEnds {
    NodeId from;
    NodeId to;

    constexpr bool operator==(const EdgeEnds&) const noexcept = default;
};

// Locations that share one building-local floor label. Floor labels are not
// elevations: "2F" in two buildings is two unrelated groups.
struct FloorGroup {
    std::string building;
    std::string floor_label;
    std::size_t offset{};
    std::size_t count{};

    [[nodiscard]] constexpr std::size_t size() const noexcept { return count; }

    // Sort/lookup key, shared by Graph::floor and Graph::nodes_in_building.
    [[nodiscard]] std::pair<std::string_view, std::string_view> key() const noexcept {
        return {building, floor_label};
    }
};

// Counts and data-coverage figures for one built graph.
struct GraphStats {
    std::size_t locations{};
    std::size_t connections{};
    std::size_t buildings{};
    std::size_t floors{};
    std::size_t vertical_connections{};
    std::size_t open_connections{};
    std::size_t closed_connections{};
    std::size_t unknown_availability{};
    std::size_t step_free_connections{};
    std::size_t unknown_step_free{};
    std::size_t timed_connections{};

    [[nodiscard]] constexpr double timed_fraction() const noexcept {
        return connections == 0 ? 0.0 : static_cast<double>(timed_connections) / static_cast<double>(connections);
    }
};

// Predicates usable with the filtered traversal members below. A function
// pointer or a capturing lambda both satisfy this concept.
template <class Pred>
concept edge_filter = std::copy_constructible<Pred> && std::predicate<const Pred&, const Connection&>;

// An immutable, directed graph over building-specific floor labels.
//
// Node and edge ids are dense indexes into locations() and connections(), so
// routing algorithms can use plain arrays. Adjacency is stored once in
// compressed rows (CSR), which makes out_edges()/in_edges() allocation-free
// spans. The graph is a value type: copying or moving it is safe, and every
// returned span stays valid for the lifetime of the graph object.
class Graph {
public:
    Graph(const Graph&) = default;
    Graph(Graph&&) noexcept = default;
    Graph& operator=(const Graph&) = default;
    Graph& operator=(Graph&&) noexcept = default;
    ~Graph() = default;

    // --- size -------------------------------------------------------------
    [[nodiscard]] bool empty() const noexcept { return locations_.empty(); }
    [[nodiscard]] std::size_t location_count() const noexcept { return locations_.size(); }
    [[nodiscard]] std::size_t connection_count() const noexcept { return connections_.size(); }

    // --- record access ----------------------------------------------------
    [[nodiscard]] std::span<const Location> locations() const noexcept { return locations_; }
    [[nodiscard]] std::span<const Connection> connections() const noexcept { return connections_; }
    [[nodiscard]] std::span<const EdgeEnds> edge_ends() const noexcept { return ends_; }

    // Checked accessors: an invalid or foreign id throws std::out_of_range.
    [[nodiscard]] const Location& location(NodeId id) const;
    [[nodiscard]] const Connection& connection(EdgeId id) const;
    [[nodiscard]] const EdgeEnds& edge_ends(EdgeId id) const;
    [[nodiscard]] NodeId source(EdgeId id) const;
    [[nodiscard]] NodeId target(EdgeId id) const;

    // Heterogeneous lookup; returns nullopt when the id is unknown.
    [[nodiscard]] std::optional<NodeId> find_location(std::string_view location_id) const noexcept;
    [[nodiscard]] std::optional<EdgeId> find_connection(std::string_view connection_id) const noexcept;

    // --- iteration --------------------------------------------------------
    [[nodiscard]] auto nodes() const noexcept {
        return std::views::iota(std::uint32_t{0}, static_cast<std::uint32_t>(locations_.size())) |
               std::views::transform([](std::uint32_t index) noexcept { return NodeId{index}; });
    }

    [[nodiscard]] auto edges() const noexcept {
        return std::views::iota(std::uint32_t{0}, static_cast<std::uint32_t>(connections_.size())) |
               std::views::transform([](std::uint32_t index) noexcept { return EdgeId{index}; });
    }

    // Outgoing and incoming adjacency, in connection insertion order.
    [[nodiscard]] std::span<const EdgeId> out_edges(NodeId id) const noexcept;
    [[nodiscard]] std::span<const EdgeId> in_edges(NodeId id) const noexcept;
    [[nodiscard]] std::size_t out_degree(NodeId id) const noexcept { return out_edges(id).size(); }
    [[nodiscard]] std::size_t in_degree(NodeId id) const noexcept { return in_edges(id).size(); }

    // Lazy views over endpoint ids. They reference this graph, not a copy.
    [[nodiscard]] auto neighbors(NodeId id) const noexcept {
        return out_edges(id) | std::views::transform([this](EdgeId edge) noexcept { return ends_[edge.value()].to; });
    }

    [[nodiscard]] auto predecessors(NodeId id) const noexcept {
        return in_edges(id) | std::views::transform([this](EdgeId edge) noexcept { return ends_[edge.value()].from; });
    }

    // Filtered adjacency: only edges whose connection satisfies `pred`. Pair it
    // with the predicates in "campusroute/graph/policy.hpp".
    template <class Pred>
        requires edge_filter<Pred>
    [[nodiscard]] auto outgoing(NodeId id, Pred pred) const {
        return out_edges(id) | std::views::filter([this, pred = std::move(pred)](EdgeId edge) {
                   return std::invoke(pred, connection(edge));
               });
    }

    template <class Pred>
        requires edge_filter<Pred>
    [[nodiscard]] auto incoming(NodeId id, Pred pred) const {
        return in_edges(id) | std::views::filter([this, pred = std::move(pred)](EdgeId edge) {
                   return std::invoke(pred, connection(edge));
               });
    }

    template <class Pred>
        requires edge_filter<Pred>
    [[nodiscard]] auto neighbors_where(NodeId id, Pred pred) const {
        return outgoing(id, std::move(pred)) |
               std::views::transform([this](EdgeId edge) noexcept { return ends_[edge.value()].to; });
    }

    // --- building/floor grouping -----------------------------------------
    [[nodiscard]] std::span<const std::string> buildings() const noexcept { return buildings_; }
    [[nodiscard]] std::span<const FloorGroup> floors() const noexcept { return floors_; }

    // nullptr when the building/floor pair has no locations in this graph.
    [[nodiscard]] const FloorGroup* floor(std::string_view building, std::string_view floor_label) const noexcept;

    [[nodiscard]] std::span<const NodeId> nodes_on_floor(std::string_view building,
                                                          std::string_view floor_label) const noexcept;
    [[nodiscard]] std::span<const NodeId> nodes_in_building(std::string_view building) const noexcept;

    // Floor labels only compare within a building. These are noexcept because
    // they index internal tables directly; pass ids obtained from this graph.
    [[nodiscard]] bool same_level(NodeId lhs, NodeId rhs) const noexcept;
    [[nodiscard]] bool crosses_level(EdgeId id) const noexcept;

    [[nodiscard]] auto vertical_edges() const noexcept {
        return edges() | std::views::filter([this](EdgeId edge) noexcept { return crosses_level(edge); });
    }

    // --- derived figures --------------------------------------------------
    [[nodiscard]] GraphStats stats() const noexcept;

private:
    friend class GraphBuilder;

    // Precondition: every endpoint exists and ids are unique; the builder has
    // already run validation before constructing a Graph.
    Graph(std::vector<Location> locations, std::vector<Connection> connections);

    std::vector<Location> locations_;
    std::vector<Connection> connections_;
    std::vector<EdgeEnds> ends_;

    std::vector<std::uint32_t> out_offset_;  // size locations + 1
    std::vector<EdgeId> out_edges_;
    std::vector<std::uint32_t> in_offset_;   // size locations + 1
    std::vector<EdgeId> in_edges_;

    std::vector<NodeId> nodes_by_key_;     // sorted by location id
    std::vector<EdgeId> edges_by_key_;     // sorted by connection id
    std::vector<NodeId> nodes_by_floor_;   // sorted by (building, floor label, id)
    std::vector<FloorGroup> floors_;       // sorted by (building, floor label)
    std::vector<std::string> buildings_;   // sorted unique building names
};

}  // namespace campusroute::graph
