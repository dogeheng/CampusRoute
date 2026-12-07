#include "campusroute/graph/graph.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace campusroute::graph {
namespace {

[[nodiscard]] NodeId node_at(std::size_t index) noexcept {
    return NodeId{static_cast<NodeId::value_type>(index)};
}

[[nodiscard]] EdgeId edge_at(std::size_t index) noexcept {
    return EdgeId{static_cast<EdgeId::value_type>(index)};
}

}  // namespace

Graph::Graph(std::vector<Location> locations, std::vector<Connection> connections)
    : locations_(std::move(locations)), connections_(std::move(connections)) {
    // NodeId{} and EdgeId{} are invalid, so npos indexes are reserved.
    if (locations_.size() >= NodeId::npos || connections_.size() >= EdgeId::npos) {
        throw std::length_error{"CampusRoute: graph exceeds the 32-bit index space"};
    }

    const std::size_t node_count = locations_.size();
    const std::size_t edge_count = connections_.size();

    // Location ids, sorted for heterogeneous lookup.
    nodes_by_key_.reserve(node_count);
    for (std::size_t index = 0; index < node_count; ++index) {
        nodes_by_key_.push_back(node_at(index));
    }
    std::ranges::sort(nodes_by_key_, std::less<>{}, [this](NodeId node) noexcept {
        return std::string_view{locations_[node.value()].id};
    });

    // Connection ids, sorted for the same reason.
    edges_by_key_.reserve(edge_count);
    for (std::size_t index = 0; index < edge_count; ++index) {
        edges_by_key_.push_back(edge_at(index));
    }
    std::ranges::sort(edges_by_key_, std::less<>{}, [this](EdgeId edge) noexcept {
        return std::string_view{connections_[edge.value()].id};
    });

    // Building-local floor groups. Sorting by label groups equal labels even
    // though labels like "10F" and "2F" sort lexicographically.
    nodes_by_floor_ = nodes_by_key_;
    std::ranges::sort(nodes_by_floor_, std::less<>{}, [this](NodeId node) noexcept {
        const Location& location = locations_[node.value()];
        return std::tuple{std::string_view{location.building}, std::string_view{location.floor_label},
                          std::string_view{location.id}};
    });

    for (std::size_t begin = 0; begin < node_count;) {
        const Location& first = locations_[nodes_by_floor_[begin].value()];
        std::size_t end = begin + 1;
        while (end < node_count) {
            const Location& next = locations_[nodes_by_floor_[end].value()];
            if (next.building != first.building || next.floor_label != first.floor_label) {
                break;
            }
            ++end;
        }
        if (buildings_.empty() || buildings_.back() != first.building) {
            buildings_.push_back(first.building);
        }
        floors_.push_back(FloorGroup{.building = first.building,
                                     .floor_label = first.floor_label,
                                     .offset = begin,
                                     .count = end - begin});
        begin = end;
    }

    // Resolve endpoints once; validation guarantees that they exist.
    ends_.reserve(edge_count);
    for (const Connection& edge : connections_) {
        const std::optional<NodeId> from = find_location(edge.from_id);
        const std::optional<NodeId> to = find_location(edge.to_id);
        if (!from.has_value() || !to.has_value()) {
            throw std::logic_error{"CampusRoute: connection references a location that is not in the graph"};
        }
        ends_.push_back(EdgeEnds{.from = *from, .to = *to});
    }

    // Compressed adjacency rows: offsets plus one flat list per direction.
    out_offset_.assign(node_count + 1, 0);
    in_offset_.assign(node_count + 1, 0);
    for (const EdgeEnds& ends : ends_) {
        ++out_offset_[ends.from.value() + 1];
        ++in_offset_[ends.to.value() + 1];
    }
    std::partial_sum(out_offset_.begin(), out_offset_.end(), out_offset_.begin());
    std::partial_sum(in_offset_.begin(), in_offset_.end(), in_offset_.begin());

    out_edges_.resize(edge_count);
    in_edges_.resize(edge_count);

    std::vector<std::uint32_t> cursor = out_offset_;
    for (std::size_t index = 0; index < edge_count; ++index) {
        const std::uint32_t from = ends_[index].from.value();
        out_edges_[cursor[from]++] = edge_at(index);
    }

    cursor = in_offset_;
    for (std::size_t index = 0; index < edge_count; ++index) {
        const std::uint32_t to = ends_[index].to.value();
        in_edges_[cursor[to]++] = edge_at(index);
    }
}

const Location& Graph::location(NodeId id) const {
    if (!id.valid() || id.value() >= locations_.size()) {
        throw std::out_of_range{"CampusRoute: location id is out of range"};
    }
    return locations_[id.value()];
}

const Connection& Graph::connection(EdgeId id) const {
    if (!id.valid() || id.value() >= connections_.size()) {
        throw std::out_of_range{"CampusRoute: connection id is out of range"};
    }
    return connections_[id.value()];
}

const EdgeEnds& Graph::edge_ends(EdgeId id) const {
    if (!id.valid() || id.value() >= ends_.size()) {
        throw std::out_of_range{"CampusRoute: connection id is out of range"};
    }
    return ends_[id.value()];
}

NodeId Graph::source(EdgeId id) const {
    return edge_ends(id).from;
}

NodeId Graph::target(EdgeId id) const {
    return edge_ends(id).to;
}

std::optional<NodeId> Graph::find_location(std::string_view location_id) const noexcept {
    const auto found = std::ranges::lower_bound(nodes_by_key_, location_id, std::less<>{}, [this](NodeId node) noexcept {
        return std::string_view{locations_[node.value()].id};
    });
    if (found == nodes_by_key_.end()) {
        return std::nullopt;
    }
    if (std::string_view{locations_[found->value()].id} != location_id) {
        return std::nullopt;
    }
    return *found;
}

std::optional<EdgeId> Graph::find_connection(std::string_view connection_id) const noexcept {
    const auto found = std::ranges::lower_bound(edges_by_key_, connection_id, std::less<>{}, [this](EdgeId edge) noexcept {
        return std::string_view{connections_[edge.value()].id};
    });
    if (found == edges_by_key_.end()) {
        return std::nullopt;
    }
    if (std::string_view{connections_[found->value()].id} != connection_id) {
        return std::nullopt;
    }
    return *found;
}

std::span<const EdgeId> Graph::out_edges(NodeId id) const noexcept {
    if (!id.valid() || id.value() >= locations_.size()) {
        return {};
    }
    const std::uint32_t begin = out_offset_[id.value()];
    const std::uint32_t end = out_offset_[id.value() + 1];
    return std::span<const EdgeId>{out_edges_}.subspan(begin, static_cast<std::size_t>(end - begin));
}

std::span<const EdgeId> Graph::in_edges(NodeId id) const noexcept {
    if (!id.valid() || id.value() >= locations_.size()) {
        return {};
    }
    const std::uint32_t begin = in_offset_[id.value()];
    const std::uint32_t end = in_offset_[id.value() + 1];
    return std::span<const EdgeId>{in_edges_}.subspan(begin, static_cast<std::size_t>(end - begin));
}

const FloorGroup* Graph::floor(std::string_view building, std::string_view floor_label) const noexcept {
    const std::pair<std::string_view, std::string_view> key{building, floor_label};
    const auto found = std::ranges::lower_bound(floors_, key, std::less<>{}, &FloorGroup::key);
    if (found == floors_.end()) {
        return nullptr;
    }
    if (std::string_view{found->building} != building || std::string_view{found->floor_label} != floor_label) {
        return nullptr;
    }
    return &*found;
}

std::span<const NodeId> Graph::nodes_on_floor(std::string_view building, std::string_view floor_label) const noexcept {
    const FloorGroup* group = floor(building, floor_label);
    if (group == nullptr) {
        return {};
    }
    return std::span<const NodeId>{nodes_by_floor_}.subspan(group->offset, group->count);
}

std::span<const NodeId> Graph::nodes_in_building(std::string_view building) const noexcept {
    const auto first = std::ranges::lower_bound(floors_, building, std::less<>{}, [](const FloorGroup& group) noexcept {
        return std::string_view{group.building};
    });
    if (first == floors_.end() || std::string_view{first->building} != building) {
        return {};
    }
    const auto last = std::ranges::find_if(first, floors_.end(), [building](const FloorGroup& group) noexcept {
        return std::string_view{group.building} != building;
    });
    const FloorGroup& first_group = *first;
    const FloorGroup& last_group = *(last - 1);
    return std::span<const NodeId>{nodes_by_floor_}.subspan(first_group.offset,
                                                           last_group.offset + last_group.count - first_group.offset);
}

bool Graph::same_level(NodeId lhs, NodeId rhs) const noexcept {
    const Location& lhs_location = locations_[lhs.value()];
    const Location& rhs_location = locations_[rhs.value()];
    return lhs_location.building == rhs_location.building && lhs_location.floor_label == rhs_location.floor_label;
}

bool Graph::crosses_level(EdgeId id) const noexcept {
    const EdgeEnds& ends = ends_[id.value()];
    return !same_level(ends.from, ends.to);
}

GraphStats Graph::stats() const noexcept {
    GraphStats result{
        .locations = locations_.size(),
        .connections = connections_.size(),
        .buildings = buildings_.size(),
        .floors = floors_.size(),
    };

    for (const Connection& edge : connections_) {
        switch (edge.availability) {
            case Availability::open:
                ++result.open_connections;
                break;
            case Availability::closed:
                ++result.closed_connections;
                break;
            case Availability::unknown:
                ++result.unknown_availability;
                break;
        }

        if (edge.step_free.has_value()) {
            if (*edge.step_free) {
                ++result.step_free_connections;
            }
        } else {
            ++result.unknown_step_free;
        }

        if (edge.travel_time_s.has_value()) {
            ++result.timed_connections;
        }
    }

    result.vertical_connections = static_cast<std::size_t>(
        std::ranges::count_if(ends_, [this](const EdgeEnds& ends) noexcept { return !same_level(ends.from, ends.to); }));

    return result;
}

}  // namespace campusroute::graph
