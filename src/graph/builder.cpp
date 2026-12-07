#include "campusroute/graph/builder.hpp"

#include <expected>
#include <utility>
#include <vector>

namespace campusroute::graph {

std::expected<Graph, ValidationReport> GraphBuilder::build() const {
    ValidationReport report = validate();
    if (report.has_errors()) {
        return std::unexpected(std::move(report));
    }
    return Graph{locations_, connections_};
}

std::expected<Graph, ValidationReport> make_graph(std::vector<Location> locations, std::vector<Connection> connections) {
    GraphBuilder builder;
    builder.add_locations(std::move(locations));
    builder.add_connections(std::move(connections));
    return builder.build();
}

}  // namespace campusroute::graph
