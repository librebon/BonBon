#pragma once
#include "AppState.h"
#include <QIcon>

// Tool / panel icons are drawn in code. The application icon may come from brand.qrc (Bonbon).
namespace icons {
QIcon tool(Tool t);
QIcon named(const QString &name); // eye, lock, plus, trash, up, down, play, stop, prev, next, dup, swap, default, fx, layer, frame, web, canvas
QPixmap appIcon(int size);
// Align panel operations, in AlignPanel order: 0 left, 1 centre (vertical axis), 2 right,
// 3 top, 4 middle (horizontal axis), 5 bottom, 6 distribute horizontally, 7 distribute vertically,
// 8 make same width, 9 make same height. Drawn in the theme ink.
QIcon align(int how);
// Panel option-menu (hamburger) glyph in the theme ink, for panels outside the Layers footer.
QIcon optionsMenu();
// Multi-size application icon (all embedded brand sizes, or the painted Lw/Bn pixmaps).
QIcon appIconIcon();
}

