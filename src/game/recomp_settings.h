#pragma once
#include <cstddef>
#include <string>
#include <vector>

// a page of the RECOMP SETTINGS menu
namespace recomp_settings {

struct Row {
    std::string label;
    std::string value;
    std::string hint;
    bool steps;  // Left and Right change it
};

struct Page {
    const char* heading;
    const char* title;  // in the list of pages
    const char* hint;
    std::vector<Row> (*rows)(size_t selected);
    void (*step)(size_t row, int step);
    bool (*enter)(size_t row);  // true goes back to the list
    void (*leave)();
    bool (*waiting)();  // null, or true while the page waits for a key: only Back works, and calls leave
};

std::string Capitalized(const std::string& text);  // the F10 panel's capitals as the game writes

}  // namespace recomp_settings
