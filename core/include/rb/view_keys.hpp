#pragma once

namespace rb {

// Select is Square, Search is Triangle, Downloads is Start, Previous and Next (a page, or 5 rows of a list) are L1 and R1,
// PreviousLetter and NextLetter are L2 and R2, ChangeView is the Select button, Sort is R3. View::keys says what each one
// does now. Without a menu, so on a PSP: L and R are PreviousTab and NextTab where View::keys has NextTab, else Previous and
// Next. Left and Right go to another letter in a library.
enum class Key { Up, Down, Left, Right, Ok, Back, Select, Search, Downloads, Previous, Next, PreviousLetter, NextLetter,
                 ChangeView, Sort, PreviousTab, NextTab };

// How the page is laid out. Card: a panel over the page in View::under, with a title, rows and keys. Room: the games that may
// be deleted, only on a PSP.
enum class Kind { Rows, Pairing, Home, Library, Game, Downloads, Card, Room };

}  // namespace rb
