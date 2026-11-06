#include "campusroute/project_info.hpp"

#include <iostream>

int main() {
    std::cout << "CampusRoute " << campusroute::project_version() << '\n'
              << "Project scaffold: routing and SQLite integration are not implemented yet.\n";
    return 0;
}
