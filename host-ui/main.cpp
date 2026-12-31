/*
 * Runs one external app's GUI on a PC, driven by text commands on stdin:
 *
 *   key up|down|left|right|select|back     front-panel keys
 *   enc N                                  turn the encoder N clicks
 *   touch X Y                              tap the screen
 *   power DB                               one ChannelStatistics report from "the M4"
 *   msg ID HEX                             any other message: its ID and the bytes after it
 *   tick                                   one second passes
 *   shot FILE.ppm                          save the screen ("-" writes to stdout)
 *
 * viewer.py is the interactive window on top of this.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.hpp"

#include <cstdio>
#include <iostream>
#include <map>
#include <sstream>

#include "rtc_time.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"  // after ui_navigation.hpp: the two include each other

#define CONCAT_(a, b) a##b
#define CONCAT(a, b) CONCAT_(a, b)
#define APP_INFO CONCAT(_application_information_, APP)
extern "C" application_information_t APP_INFO;

/* ---- The view stack, trimmed from ui_navigation.cpp -------------------- */

namespace ui {

Widget* NavigationView::view() const { return children_.empty() ? nullptr : children_[0]; }
void NavigationView::free_view() {
    if (auto* v = view()) {
        v->blur();
        remove_child(v);
    }
}
void NavigationView::update_view() {
    if (view_stack.empty()) return;
    auto* top = view_stack.back().view.get();
    add_child(top);
    top->set_parent_rect({{0, 0}, size()});
    focus();
    set_dirty();
    if (on_view_changed) on_view_changed(*top);
}
View* NavigationView::push_view(std::unique_ptr<View> v) {
    free_view();
    auto* p = v.get();
    view_stack.emplace_back(ViewState{std::move(v), {}});
    update_view();
    return p;
}
void NavigationView::pop(bool update) {
    if (view_stack.size() <= 1) return;
    auto on_pop = view_stack.back().on_pop;
    free_view();
    view_stack.pop_back();
    if (update) update_view();
    if (on_pop) on_pop();
}
bool NavigationView::set_on_pop(std::function<void()> f) {
    if (view_stack.size() <= 1 || view_stack.back().on_pop) return false;
    view_stack.back().on_pop = f;
    return true;
}
void NavigationView::focus() {
    if (view()) view()->focus();
}
void NavigationView::display_modal(const std::string& title, const std::string& message) {
    fprintf(stderr, "[modal] %s: %s\n", title.c_str(), message.c_str());
}
void NavigationView::display_modal(const std::string& title, const std::string& message, modal_t,
                                   std::function<void(bool)>, bool) {
    display_modal(title, message);
}

/* Stands in for the main menu, so that Back has somewhere to go. */
class HomeView : public View {
   public:
    HomeView(NavigationView&) { set_focusable(true); }
    std::string title() const override { return "Menu"; }
};

/* Title bar plus navigation area, laid out as on the device. */
class Screen : public View {
   public:
    Screen(Context& context) : View{{0, 0, host::screen_w, host::screen_h}}, context_{context} {
        set_style(Theme::getInstance()->bg_darkest);
        add_children({&title_, &nav});
        title_.set_style(Theme::getInstance()->bg_dark);
        nav.set_parent_rect({0, 16, host::screen_w, host::screen_h - 16});
        nav.on_view_changed = [this](const View& v) { title_.set(" < " + v.title()); };
        nav.push<HomeView>();
    }
    Context& context() const override { return context_; }

   private:
    Context& context_;
    Text title_{{0, 0, host::screen_w, 16}, ""};

   public:
    NavigationView nav{};
};

}  // namespace ui

/* ---- Input, mirroring event_m0.cpp ------------------------------------- */

static ui::Widget* touch_widget(ui::Widget* w, ui::TouchEvent e) {
    if (w->hidden()) return nullptr;
    auto& children = w->children();
    for (auto it = children.rbegin(); it != children.rend(); ++it)
        if (auto* hit = touch_widget(*it, e)) return hit;
    return w->screen_rect().contains(e.point) && w->on_touch(e) ? w : nullptr;
}

static bool save(const std::string& path) {
    FILE* f = path == "-" ? stdout : fopen(path.c_str(), "wb");
    if (!f) return false;
    fprintf(f, "P6 %d %d 255\n", host::screen_w, host::screen_h);
    for (auto& row : host::framebuffer)
        for (const uint16_t v : row) {
            const int r = v >> 11, g = v >> 5 & 63, b = v & 31;
            const uint8_t rgb[3] = {uint8_t(r << 3 | r >> 2), uint8_t(g << 2 | g >> 4), uint8_t(b << 3 | b >> 2)};
            fwrite(rgb, 1, 3, f);
        }
    fflush(f);
    if (f != stdout) fclose(f);
    return true;
}

int main(int argc, char** argv) {
    if (argc > 1) host::sd_root = argv[1];

    ui::Context context;
    ui::Screen screen{context};
    ui::Painter painter;
    APP_INFO.externalAppEntry(screen.nav);
    painter.paint_widget_tree(&screen);

    static const std::map<std::string, ui::KeyEvent> keys = {
        {"right", ui::KeyEvent::Right}, {"left", ui::KeyEvent::Left}, {"down", ui::KeyEvent::Down},
        {"up", ui::KeyEvent::Up}, {"select", ui::KeyEvent::Select}, {"back", ui::KeyEvent::Back}};

    for (std::string line; std::getline(std::cin, line);) {
        std::istringstream in{line};
        std::string cmd, arg;
        in >> cmd;
        bool ok = true;
        if (cmd.empty() || cmd[0] == '#') continue;
        if (cmd == "key") {
            in >> arg;
            const auto it = keys.find(arg);
            if ((ok = it != keys.end())) {
                auto* w = context.focus_manager().focus_widget();
                while (w && !w->on_key(it->second)) w = w->parent();
                if (!w && arg == "back") screen.nav.pop();
                else if (!w) context.focus_manager().update(&screen, it->second);
            }
        } else if (cmd == "enc") {
            int n = 0;
            ok = bool(in >> n);
            auto* w = context.focus_manager().focus_widget();
            while (ok && w && !w->on_encoder(n)) w = w->parent();
        } else if (cmd == "touch") {
            int x = 0, y = 0;
            ok = bool(in >> x >> y);
            ui::TouchEvent e{{x, y}, ui::TouchEvent::Type::Start};
            if (auto* w = ok ? touch_widget(&screen, e) : nullptr) {
                w->on_touch(e);
                e.type = ui::TouchEvent::Type::End;
                w->on_touch(e);
            }
        } else if (cmd == "power") {
            int db = 0;
            ok = bool(in >> db);
            ChannelStatisticsMessage m{ChannelStatistics{db, 1}};
            if (ok) host::send(m);
        } else if (cmd == "msg") {
            uint32_t id = 0;
            ok = bool(in >> id >> arg) && arg.size() % 2 == 0 && arg.size() / 2 <= Message::MAX_SIZE - sizeof(Message);
            if (ok) {
                alignas(Message) uint8_t raw[Message::MAX_SIZE]{};
                auto* m = new (raw) Message{static_cast<Message::ID>(id)};
                for (size_t i = 0; i < arg.size() / 2; i++)
                    raw[sizeof(Message) + i] = std::stoi(arg.substr(2 * i, 2), nullptr, 16);
                host::send(*m);
            }
        } else if (cmd == "tick") {
            rtc_time::signal_tick_second.emit();
        } else if (cmd == "shot") {
            in >> arg;
            painter.paint_widget_tree(&screen);
            ok = save(arg);
        } else {
            ok = false;
        }
        if (!ok) {
            fprintf(stderr, "bad command: %s\n", line.c_str());
            return 1;
        }
        painter.paint_widget_tree(&screen);
    }
}
