/*
 * Text that changes several times a second, without flicker: nothing is erased first, as the firmware's widgets
 * do. Each line is written over the one before, with spaces up to its end.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef __DV_TEXT_H__
#define __DV_TEXT_H__

#include "ui_widget.hpp"

#include <string>

namespace dv {

// App: any type of the app's namespace, by which the linker keeps this code with the app.
// A line of the rectangle, with a second text at its right end.
template <typename App>
__attribute__((noinline)) void draw_line(ui::Painter& painter, const ui::Rect& r, const int line, const ui::Style& style, const std::string& text,
                                         const ui::Style* right_style = nullptr, const char* right = "") {
    ui::Point p{r.left(), r.top() + line * 16};
    p += {painter.draw_string(p, style, text), 0};
    for (const int end = r.right() - 8 * static_cast<int>(strlen(right)); p.x() < end;) p += {painter.draw_char(p, style, ' '), 0};
    if (*right) painter.draw_string(p, *right_style, right);
}

template <typename App>
class SteadyText : public ui::Text {
   public:
    using ui::Text::Text;
    void paint(ui::Painter& painter) override { draw_line<App>(painter, screen_rect(), 0, style(), text); }
};

}  // namespace dv

#endif
