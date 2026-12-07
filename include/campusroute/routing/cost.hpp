#pragma once

#include "campusroute/routing/route.hpp"

#include <optional>

namespace campusroute::routing {

// Cost of one edge in seconds under the given policy, or nullopt when the edge
// is unusable. Closed edges are always excluded; step-free mode requires a
// verified step-free connection; unknown availability is open by default, while
// restricted access is opt-in.
[[nodiscard]] std::optional<double> edge_cost(const graph::Graph& graph, graph::EdgeId edge,
                                              const RouteOptions& options);

}  // namespace campusroute::routing
