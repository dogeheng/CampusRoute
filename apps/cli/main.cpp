#include "campusroute/project_info.hpp"
#include "campusroute/routing/route.hpp"
#include "campusroute/storage/dataset.hpp"
#include "campusroute/storage/error.hpp"
#include "campusroute/storage/sqlite.hpp"

#include <cstdlib>
#include <format>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace {

using campusroute::TravelMode;
using campusroute::has_mode;
using campusroute::storage::connection_scope;

struct cli_options {
    std::string database_path;
    connection_scope scope{connection_scope::all};
    std::string from_id;
    std::string to_id;
    TravelMode mode{TravelMode::fastest};
    bool show_floors{};
    bool help{};
};

[[nodiscard]] std::optional<TravelMode> parse_mode(std::string_view text) {
    if (text == "fastest") {
        return TravelMode::fastest;
    }
    if (text == "step-free" || text == "step_free") {
        return TravelMode::step_free;
    }
    if (text == "weather" || text == "weather-protected") {
        return TravelMode::weather_protected;
    }
    return std::nullopt;
}

[[nodiscard]] std::optional<TravelMode> parse_modes(std::string_view text) {
    TravelMode modes{TravelMode::fastest};
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t comma = text.find(',', start);
        const std::string_view token =
            text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start);
        if (token.empty()) {
            return std::nullopt;
        }
        const auto mode = parse_mode(token);
        if (!mode.has_value()) {
            return std::nullopt;
        }
        modes = modes | *mode;
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1;
    }
    return modes;
}

[[nodiscard]] std::string mode_name(TravelMode mode) {
    if (mode == TravelMode::fastest) {
        return "fastest";
    }

    std::string name;
    if (has_mode(mode, TravelMode::step_free)) {
        name = "step-free";
    }
    if (has_mode(mode, TravelMode::weather_protected)) {
        if (!name.empty()) {
            name += "+";
        }
        name += "weather-protected";
    }
    return name;
}

void print_usage(std::string_view program) {
    std::cout << "Usage: " << program
              << " --db <path> [--all | --verified-open] [--floors] [--from <id> --to <id> [--mode <mode>[,<mode>...]]]\n"
              << "\n"
              << "  --db <path>       read-only SQLite database built by scripts/build_map_dataset.py\n"
              << "  --all             use every candidate connection (default)\n"
              << "  --verified-open   use only the verified_open_connections view\n"
              << "  --floors          list the floor index after the graph summary\n"
              << "  --from <id>       start location id (for example CEPSR:1F)\n"
              << "  --to <id>         destination location id\n"
              << "  --mode <modes>    fastest (default); combine step-free and weather-protected\n"
              << "                    with a comma or by repeating --mode\n"
              << "  --help            show this message\n";
}

[[nodiscard]] std::optional<cli_options> parse_options(std::span<char*> arguments) {
    cli_options options;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view argument{arguments[index]};
        if (argument == "--db") {
            if (++index >= arguments.size()) {
                return std::nullopt;
            }
            options.database_path = arguments[index];
        } else if (argument == "--all") {
            options.scope = connection_scope::all;
        } else if (argument == "--verified-open") {
            options.scope = connection_scope::verified_open;
        } else if (argument == "--floors") {
            options.show_floors = true;
        } else if (argument == "--from") {
            if (++index >= arguments.size()) {
                return std::nullopt;
            }
            options.from_id = arguments[index];
        } else if (argument == "--to") {
            if (++index >= arguments.size()) {
                return std::nullopt;
            }
            options.to_id = arguments[index];
        } else if (argument == "--mode") {
            if (++index >= arguments.size()) {
                return std::nullopt;
            }
            const auto modes = parse_modes(arguments[index]);
            if (!modes.has_value()) {
                return std::nullopt;
            }
            options.mode = options.mode | *modes;
        } else if (argument == "--help" || argument == "-h") {
            options.help = true;
        } else {
            return std::nullopt;
        }
    }
    if (!options.help && options.database_path.empty()) {
        return std::nullopt;
    }
    if (!options.help && options.from_id.empty() != options.to_id.empty()) {
        return std::nullopt;
    }
    return options;
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> arguments{argv, static_cast<std::size_t>(argc)};
    std::cout << "CampusRoute " << campusroute::project_version() << '\n';

    if (arguments.size() == 1) {
        print_usage(arguments[0]);
        std::cout << "\nGraph, SQLite storage, and routing are implemented; the full route interface is next.\n";
        return EXIT_SUCCESS;
    }

    const std::optional<cli_options> options = parse_options(arguments);
    if (!options.has_value()) {
        std::cerr << "campusroute: invalid arguments\n";
        print_usage(arguments[0]);
        return EXIT_FAILURE;
    }
    if (options->help) {
        print_usage(arguments[0]);
        return EXIT_SUCCESS;
    }

    auto database = campusroute::storage::Database::open(options->database_path,
                                                         campusroute::storage::open_mode::read_only);
    if (!database.has_value()) {
        std::cerr << "campusroute: " << campusroute::storage::format_error(database.error()) << '\n';
        return EXIT_FAILURE;
    }

    std::cout << std::format("SQLite {}  {}\n", database->library_version(), database->path());

    auto graph = campusroute::storage::load_graph(*database, {.scope = options->scope});
    if (!graph.has_value()) {
        std::cerr << "campusroute: " << campusroute::storage::format_error(graph.error()) << '\n';
        return EXIT_FAILURE;
    }

    const auto stats = graph->stats();
    std::cout << std::format(
        "locations {}  connections {}  buildings {}  floors {}\n"
        "open {}  closed {}  unknown availability {}  vertical {}\n"
        "step-free {}  unknown step-free {}  timed {} ({:.0f}%)\n",
        stats.locations, stats.connections, stats.buildings, stats.floors, stats.open_connections,
        stats.closed_connections, stats.unknown_availability, stats.vertical_connections, stats.step_free_connections,
        stats.unknown_step_free, stats.timed_connections, stats.timed_fraction() * 100.0);

    if (options->show_floors) {
        auto floors = campusroute::storage::read_floor_index(*database);
        if (!floors.has_value()) {
            std::cerr << "campusroute: " << campusroute::storage::format_error(floors.error()) << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "\nfloor index\n";
        for (const auto& floor : *floors) {
            std::cout << std::format("  {:<8} {:<5} {:<12} {}\n", floor.building, floor.floor_label, floor.map_mode,
                                     floor.has_drawing ? std::format("{} points", floor.map_point_count) : "no drawing");
        }
    }

    if (!options->from_id.empty()) {
        auto route = campusroute::routing::route_between(*graph, options->from_id, options->to_id,
                                                         {.mode = options->mode});
        if (!route.has_value()) {
            std::cerr << "campusroute: " << campusroute::routing::format_error(route.error()) << '\n';
            return EXIT_FAILURE;
        }

        std::cout << std::format("\nroute {} -> {}  [{}]\n  cost {:.1f}s  expanded {}  frontier peak {}\n  ",
                                 options->from_id, options->to_id, mode_name(options->mode), route->cost,
                                 route->stats.expanded, route->stats.frontier_peak);
        for (std::size_t index = 0; index < route->nodes.size(); ++index) {
            if (index > 0) {
                std::cout << " -> ";
            }
            std::cout << graph->location(route->nodes[index]).id;
        }
        std::cout << '\n';
        for (const auto edge : route->edges) {
            std::cout << std::format("  edge {}\n", graph->connection(edge).id);
        }
    }

    return EXIT_SUCCESS;
}
