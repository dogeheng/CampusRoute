#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <limits>

namespace campusroute::graph {

struct node_tag;
struct edge_tag;

// A dense, strongly typed index into a graph's location or connection table.
// Distinct tags keep node ids and edge ids from being mixed up, and a
// default-constructed id is always invalid instead of silently naming index 0.
template <class Tag>
class basic_id {
public:
    using value_type = std::uint32_t;

    static constexpr value_type npos = std::numeric_limits<value_type>::max();

    constexpr basic_id() noexcept = default;
    constexpr explicit basic_id(value_type value) noexcept : value_{value} {}

    [[nodiscard]] static constexpr basic_id invalid() noexcept { return basic_id{}; }

    [[nodiscard]] constexpr bool valid() const noexcept { return value_ != npos; }
    [[nodiscard]] constexpr value_type value() const noexcept { return value_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return valid(); }

    constexpr bool operator==(const basic_id&) const noexcept = default;
    constexpr auto operator<=>(const basic_id&) const noexcept = default;

private:
    value_type value_{npos};
};

using NodeId = basic_id<node_tag>;
using EdgeId = basic_id<edge_tag>;

}  // namespace campusroute::graph

namespace std {

template <class Tag>
struct hash<campusroute::graph::basic_id<Tag>> {
    [[nodiscard]] std::size_t operator()(const campusroute::graph::basic_id<Tag>& id) const noexcept {
        return std::hash<typename campusroute::graph::basic_id<Tag>::value_type>{}(id.value());
    }
};

}  // namespace std
