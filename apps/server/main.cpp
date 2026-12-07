// campusroute_server: serves the routing library as a local JSON API plus a
// static web directory. Request logic lives in api.cpp; this file only parses
// arguments and wires handlers into cpp-httplib.

#include "api.hpp"

#include "campusroute/storage/dataset.hpp"
#include "campusroute/storage/error.hpp"
#include "campusroute/storage/sqlite.hpp"

#include <httplib.h>

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace {

constexpr const char* listen_host = "127.0.0.1";
constexpr const char* json_content_type = "application/json; charset=utf-8";

struct server_options {
    std::string database_path;
    int port{8080};
    std::string web_dir{"apps/web"};
    bool help{};
};

void print_usage(std::string_view program) {
    std::cout << "Usage: " << program << " --db <path> [--port <port>] [--web <dir>]\n"
              << "\n"
              << "  --db <path>    read-only SQLite database built by scripts/build_map_dataset.py\n"
              << "  --port <port>  TCP port on 127.0.0.1 (default 8080)\n"
              << "  --web <dir>    directory of static files served at / (default apps/web)\n"
              << "  --help         show this message\n";
}

[[nodiscard]] std::optional<int> parse_port(std::string_view text) {
    int port = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), port);
    if (error != std::errc{} || end != text.data() + text.size() || port < 1 || port > 65535) {
        return std::nullopt;
    }
    return port;
}

// Returns nullopt and prints the reason when the arguments are invalid.
[[nodiscard]] std::optional<server_options> parse_options(std::span<char*> arguments) {
    server_options options;
    for (std::size_t index = 1; index < arguments.size(); ++index) {
        const std::string_view argument{arguments[index]};
        const bool takes_value = argument == "--db" || argument == "--port" || argument == "--web";
        if (takes_value && index + 1 >= arguments.size()) {
            std::cerr << "campusroute_server: " << argument << " needs a value\n";
            return std::nullopt;
        }
        if (argument == "--db") {
            options.database_path = arguments[++index];
        } else if (argument == "--port") {
            const std::string_view value{arguments[++index]};
            const auto port = parse_port(value);
            if (!port) {
                std::cerr << "campusroute_server: invalid port '" << value << "'\n";
                return std::nullopt;
            }
            options.port = *port;
        } else if (argument == "--web") {
            options.web_dir = arguments[++index];
        } else if (argument == "--help" || argument == "-h") {
            options.help = true;
        } else {
            std::cerr << "campusroute_server: unknown argument '" << argument << "'\n";
            return std::nullopt;
        }
    }
    if (!options.help && options.database_path.empty()) {
        std::cerr << "campusroute_server: --db is required\n";
        return std::nullopt;
    }
    return options;
}

[[nodiscard]] std::optional<std::string> query_param(const httplib::Request& request, const char* name) {
    if (!request.has_param(name)) {
        return std::nullopt;
    }
    return request.get_param_value(name);
}

}  // namespace

int main(int argc, char** argv) {
    const std::span<char*> arguments{argv, static_cast<std::size_t>(argc)};
    const std::string_view program = arguments.empty() ? "campusroute_server" : arguments[0];

    const std::optional<server_options> options = parse_options(arguments);
    if (!options) {
        print_usage(program);
        return EXIT_FAILURE;
    }
    if (options->help) {
        print_usage(program);
        return EXIT_SUCCESS;
    }

    std::error_code filesystem_error;
    if (!std::filesystem::is_regular_file(options->database_path, filesystem_error)) {
        std::cerr << "campusroute_server: database file not found: " << options->database_path << '\n';
        return EXIT_FAILURE;
    }
    if (!std::filesystem::is_directory(options->web_dir, filesystem_error)) {
        std::cerr << "campusroute_server: web directory not found: " << options->web_dir << '\n';
        return EXIT_FAILURE;
    }

    auto database = campusroute::storage::Database::open(options->database_path,
                                                         campusroute::storage::open_mode::read_only);
    if (!database) {
        std::cerr << "campusroute_server: " << campusroute::storage::format_error(database.error()) << '\n';
        return EXIT_FAILURE;
    }

    auto data = campusroute::server::load_map_data(*database);
    if (!data) {
        std::cerr << "campusroute_server: " << campusroute::storage::format_error(data.error()) << '\n';
        return EXIT_FAILURE;
    }

    auto loaded = campusroute::server::make_state(std::move(*data));
    if (!loaded) {
        std::cerr << "campusroute_server: graph is invalid\n" << loaded.error() << '\n';
        return EXIT_FAILURE;
    }
    const campusroute::server::ApiState state = std::move(*loaded);

    httplib::Server server;

    // cpp-httplib enables SO_REUSEPORT by default, which lets a second server
    // bind the same port without an error. Keep fast restarts on POSIX and
    // exclusive binding on Windows so a busy port is reported.
    server.set_socket_options([](socket_t sock) {
#ifdef _WIN32
        httplib::set_socket_opt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
        httplib::set_socket_opt(sock, SOL_SOCKET, SO_REUSEADDR, 1);
#endif
    });

    server.Get("/api/map", [&state](const httplib::Request&, httplib::Response& response) {
        const auto result = campusroute::server::handle_map(state);
        response.status = result.status;
        response.set_content(result.body, json_content_type);
    });

    server.Get("/api/route", [&state](const httplib::Request& request, httplib::Response& response) {
        const campusroute::server::RouteQuery query{
            .from = query_param(request, "from"),
            .to = query_param(request, "to"),
            .mode = query_param(request, "mode"),
            .closed = query_param(request, "closed"),
            .closed_elevators = query_param(request, "closed_elevators"),
            .allow_cuid_street_entry = request.get_param_value("cuid") == "1",
        };
        const auto result = campusroute::server::handle_route(state, query);
        response.status = result.status;
        response.set_content(result.body, json_content_type);
    });

    // Static files carry an ETag; "no-cache" makes browsers revalidate on each
    // load, so an edited module is never served from a stale cache.
    server.set_file_request_handler([](const httplib::Request&, httplib::Response& response) {
        response.set_header("Cache-Control", "no-cache");
    });

    if (!server.set_mount_point("/", options->web_dir)) {
        std::cerr << "campusroute_server: cannot serve web directory " << options->web_dir << '\n';
        return EXIT_FAILURE;
    }

    if (!server.bind_to_port(listen_host, options->port)) {
        std::cerr << "campusroute_server: cannot listen on " << listen_host << ':' << options->port
                  << " (port in use?)\n";
        return EXIT_FAILURE;
    }

    std::cout << "campusroute_server: " << state.data.locations.size() << " locations, "
              << state.data.connections.size() << " connections\n"
              << "campusroute_server: listening on http://" << listen_host << ':' << options->port << "/\n"
              << std::flush;

    if (!server.listen_after_bind()) {
        std::cerr << "campusroute_server: server stopped with an error\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
