// A page of rows with a cursor, for app.cpp and the pages of own_page.hpp.
#pragma once
#include "rb/app.hpp"

#include <string>
#include <vector>

namespace rb {

struct Page {
    std::string title, message;
    std::vector<Row> rows;
    size_t cursor = 0, first = 0;  // in rows; first: of those in the View
    size_t shown = rowsShown;      // the most rows in the View
    size_t answers = 0;            // the last rows, which the View has together when the cursor is on one of them
    std::string detail = {};       // as in View; only on a PSP and in pages of own_page.hpp
};

// The cursor stays on its row when it can.
void set_rows(Page&, std::vector<Row>);
// Moves the part of the list that the View has, no further than needed. Headings and facts come along with the row below them.
void scroll(Page&);
void move_in_list(Page&, int by);

}  // namespace rb
