/*
 * Everything Mayhem's widget code expects from the hardware, for a PC:
 * the LCD is a framebuffer, the SD card is a folder, the radio only remembers
 * its settings. Nothing here models RF, timing, memory limits or the M4 core.
 * Copyright (C) 2026 yung-megafone
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "app_settings.hpp"
#include "audio.hpp"
#include "baseband_api.hpp"
#include "event_m0.hpp"
#include "ff.h"
#include "irq_controls.hpp"
#include "portapack.hpp"
#include "portapack_shared_memory.hpp"
#include "rtc_time.hpp"

/* ---- LCD ------------------------------------------------------------- */

namespace host {
uint16_t framebuffer[screen_h][screen_w];
std::string sd_root = "sdcard";
}  // namespace host

static void put(int x, int y, ui::Color c) {
    if (x >= 0 && y >= 0 && x < host::screen_w && y < host::screen_h) host::framebuffer[y][x] = c.v;
}

namespace lcd {

void ILI9341::fill_rectangle(ui::Rect r, const ui::Color c) {
    for (int y = r.top(); y < r.bottom(); ++y)
        for (int x = r.left(); x < r.right(); ++x) put(x, y, c);
}
void ILI9341::fill_rectangle_unrolled8(ui::Rect r, const ui::Color c) { fill_rectangle(r, c); }
void ILI9341::draw_pixel(const ui::Point p, const ui::Color c) { put(p.x(), p.y(), c); }

void ILI9341::draw_line(const ui::Point a, const ui::Point b, const ui::Color c) {
    const int dx = b.x() - a.x(), dy = b.y() - a.y();
    const int n = std::max({std::abs(dx), std::abs(dy), 1});
    for (int i = 0; i <= n; ++i) put(a.x() + dx * i / n, a.y() + dy * i / n, c);
}

void ILI9341::draw_bitmap(const ui::Point p, const ui::Size size, const uint8_t* const data,
                          const ui::Color fg, const ui::Color bg, uint8_t zoom) {
    const int z = std::max<int>(zoom, 1);
    const bool transparent = bg.v == ui::Color::magenta().v;
    for (int i = 0; i < size.width() * size.height(); ++i) {
        const bool on = data[i >> 3] & (1U << (i & 7));
        if (!on && transparent) continue;
        const int x = p.x() + (i % size.width()) * z, y = p.y() + (i / size.width()) * z;
        for (int v = 0; v < z; ++v)
            for (int u = 0; u < z; ++u) put(x + u, y + v, on ? fg : bg);
    }
}
void ILI9341::draw_glyph(const ui::Point p, const ui::Glyph& g, const ui::Color fg, const ui::Color bg, uint8_t zoom) {
    draw_bitmap(p, g.size(), g.pixels(), fg, bg, zoom);
}
void ILI9341::draw_pixels(const ui::Rect r, const ui::Color* const colors, const size_t count) {
    for (size_t i = 0; i < count; ++i) put(r.left() + i % r.width(), r.top() + i / r.width(), colors[i]);
}

/* Hardware scrolling is not modelled: Console output wraps in place. */
void ILI9341::scroll_set_area(const ui::Coord top, const ui::Coord bottom) {
    if (top < 0 || bottom > ui::screen_height || bottom <= top) {
        // The real controller shows noise instead of the fixed rows once such an area scrolls.
        fprintf(stderr, "scroll area %d..%d is not on the screen\n", top, bottom);
        exit(1);
    }
    scroll_state.top_area = top;
    scroll_state.height = bottom - top;
}
void ILI9341::scroll_disable() {}
ui::Coord ILI9341::scroll_set_position(const ui::Coord p) { return p; }
ui::Coord ILI9341::scroll(const int32_t) { return 0; }
ui::Coord ILI9341::scroll_area_y(const ui::Coord y) const { return y + scroll_state.top_area; }

}  // namespace lcd

/* ---- Radio settings --------------------------------------------------- */

namespace portapack {
lcd::ILI9341 display;
ReceiverModel receiver_model;
}  // namespace portapack

// HOST_HZ=<Hz> starts on another frequency.
static rf::Frequency rx_frequency = getenv("HOST_HZ") ? atoll(getenv("HOST_HZ")) : 146'520'000;

rf::Frequency ReceiverModel::target_frequency() const { return rx_frequency; }
void ReceiverModel::set_target_frequency(rf::Frequency f) { rx_frequency = f; }
rf::Frequency ReceiverModel::frequency_step() const { return settings_.frequency_step; }
void ReceiverModel::set_frequency_step(rf::Frequency f) { settings_.frequency_step = f; }
void ReceiverModel::set_baseband_bandwidth(uint32_t v) { settings_.baseband_bandwidth = v; }
void ReceiverModel::set_sampling_rate(uint32_t v) { settings_.sampling_rate = v; }
uint8_t ReceiverModel::lna() const { return settings_.lna_gain_db; }
void ReceiverModel::set_lna(uint8_t v) { settings_.lna_gain_db = v; }
uint8_t ReceiverModel::vga() const { return settings_.vga_gain_db; }
void ReceiverModel::set_vga(uint8_t v) { settings_.vga_gain_db = v; }
bool ReceiverModel::rf_amp() const { return settings_.rf_amp; }
void ReceiverModel::set_rf_amp(bool v) { settings_.rf_amp = v; }
void ReceiverModel::set_modulation(Mode v) { settings_.mode = v; }
void ReceiverModel::set_nbfm_configuration(uint8_t v) { settings_.nbfm_config_index = v; }
void ReceiverModel::set_squelch_level(uint8_t v) { settings_.squelch_level = v; }
void ReceiverModel::enable() {}
void ReceiverModel::disable() {}
void ReceiverModel::initialize() { settings_ = settings_t{}; }

namespace baseband {
void run_image(const portapack::spi_flash::image_tag_t, bool) {}
void set_pitch_rssi(int32_t, bool) {}
void request_audio_beep(uint32_t freq, uint32_t, uint32_t ms) { fprintf(stderr, "[beep] %u Hz %u ms\n", freq, ms); }
void shutdown() {}
}  // namespace baseband

// Somewhere for apps to leave data for the M4. Never constructed: its queues need ChibiOS.
alignas(SharedMemory) static uint8_t shared_memory_storage[sizeof(SharedMemory)];
SharedMemory& shared_memory = reinterpret_cast<SharedMemory&>(shared_memory_storage);

namespace audio {  // silent
void set_rate(const Rate) {}
namespace output {
void start() {}
void stop() {}
}  // namespace output
namespace headphone {
volume_range_t volume_range() { return {volume_t::decibel(-99), volume_t::decibel(0)}; }
bool set_volume(const volume_t) { return true; }
}  // namespace headphone
}  // namespace audio
namespace portapack::persistent_memory {
void set_headphone_volume(const volume_t) {}
}
uint8_t ReceiverModel::normalized_headphone_volume() const { return 80; }

namespace app_settings {  // settings are not persisted here
SettingsManager::SettingsManager(std::string_view name, Mode mode, Options options)
    : SettingsManager{name, mode, options, {}} {}
SettingsManager::SettingsManager(std::string_view name, Mode, SettingBindings bindings)
    : app_name_{name}, settings_{}, bindings_{std::move(bindings)}, loaded_{false} {}
SettingsManager::SettingsManager(std::string_view name, Mode, Options, SettingBindings bindings)
    : app_name_{name}, settings_{}, bindings_{std::move(bindings)}, loaded_{false} {}
SettingsManager::~SettingsManager() {}
}  // namespace app_settings

/* ---- Not available here ------------------------------------------------ */

extern "C" void chDbgPanic(const char* msg) {
    fprintf(stderr, "[panic] %s\n", msg);
    abort();
}
/* The Makefile points screens that need the frequency manager here. */
extern "C" void host_unsupported() {
    fprintf(stderr, "[host] this screen is not available in the PC build\n");
    exit(2);
}

/* ---- Clock, keys and messages ----------------------------------------- */

namespace rtc_time {
Signal<> signal_tick_second;
rtc::RTC now(rtc::RTC& out) {
    const time_t t = time(nullptr);
    const tm* n = localtime(&t);
    out = rtc::RTC(n->tm_year + 1900, n->tm_mon + 1, n->tm_mday, n->tm_hour, n->tm_min, n->tm_sec);
    return out;
}
rtc::RTC now() {
    rtc::RTC r;
    return now(r);
}
}  // namespace rtc_time

static SwitchesState long_press;
SwitchesState get_switches_long_press_config() { return long_press; }
void set_switches_long_press_config(SwitchesState s) { long_press = s; }
bool switch_is_long_pressed(Switch) { return false; }

static std::map<Message::ID, std::function<void(Message* const)>> handlers;
MessageHandlerRegistration::MessageHandlerRegistration(const Message::ID id, std::function<void(Message* const)>&& f)
    : message_id{id} { handlers[id] = std::move(f); }
MessageHandlerRegistration::~MessageHandlerRegistration() { handlers.erase(message_id); }

namespace host {
void send(Message& m) {
    const auto it = handlers.find(m.id);
    if (it != handlers.end()) it->second(&m);
}
}  // namespace host

/* ---- SD card: FatFS calls on a host folder ----------------------------- */

static std::map<const FIL*, FILE*> files;

static std::string host_path(const TCHAR* p) {
    std::string s = host::sd_root + "/";
    for (; *p; ++p) s += *p == '\\' ? '/' : static_cast<char>(*p);
    return s;
}
FRESULT f_open(FIL* fp, const TCHAR* path, BYTE mode) {
    const auto name = host_path(path);
    const bool exists = access(name.c_str(), F_OK) == 0;
    if ((mode & FA_CREATE_NEW) && exists) return FR_EXIST;
    if (!(mode & (FA_CREATE_NEW | FA_CREATE_ALWAYS | FA_OPEN_ALWAYS)) && !exists) return FR_NO_FILE;
    FILE* f = fopen(name.c_str(), !exists || (mode & FA_CREATE_ALWAYS) ? "w+b" : (mode & FA_WRITE) ? "r+b" : "rb");
    if (!f) return FR_NO_PATH;
    memset(fp, 0, sizeof(*fp));
    fseek(f, 0, SEEK_END);
    fp->obj.objsize = ftell(f);
    if ((mode & FA_OPEN_APPEND) != FA_OPEN_APPEND) rewind(f);
    files[fp] = f;
    return FR_OK;
}
FRESULT f_close(FIL* fp) {
    const auto it = files.find(fp);
    if (it == files.end()) return FR_INVALID_OBJECT;
    fclose(it->second);
    files.erase(it);
    return FR_OK;
}
FRESULT f_read(FIL* fp, void* b, UINT n, UINT* done) { *done = fread(b, 1, n, files.at(fp)); return FR_OK; }
FRESULT f_write(FIL* fp, const void* b, UINT n, UINT* done) { *done = fwrite(b, 1, n, files.at(fp)); return FR_OK; }
FRESULT f_lseek(FIL* fp, FSIZE_t o) { return fseek(files.at(fp), o, SEEK_SET) ? FR_DISK_ERR : FR_OK; }
FRESULT f_sync(FIL* fp) { return fflush(files.at(fp)) ? FR_DISK_ERR : FR_OK; }
FRESULT f_truncate(FIL*) { return FR_DENIED; }
FRESULT f_mkdir(const TCHAR* p) { return mkdir(host_path(p).c_str(), 0755) ? FR_EXIST : FR_OK; }
FRESULT f_stat(const TCHAR* p, FILINFO* info) {
    struct stat st;
    if (stat(host_path(p).c_str(), &st)) return FR_NO_FILE;
    if (info) {
        info->fsize = st.st_size;
        info->fattrib = S_ISDIR(st.st_mode) ? AM_DIR : 0;
    }
    return FR_OK;
}
FRESULT f_unlink(const TCHAR* p) { return remove(host_path(p).c_str()) ? FR_NO_FILE : FR_OK; }
/* Not implemented yet: directory listing (FileLoadView needs it) and rename. */
FRESULT f_opendir(DIR*, const TCHAR*) { return FR_NO_PATH; }
FRESULT f_closedir(DIR*) { return FR_OK; }
FRESULT f_findfirst(DIR*, FILINFO*, const TCHAR*, const TCHAR*) { return FR_NO_PATH; }
FRESULT f_findnext(DIR*, FILINFO*) { return FR_NO_PATH; }
FRESULT f_getfree(const TCHAR*, DWORD*, FATFS**) { return FR_NOT_READY; }
FRESULT f_rename(const TCHAR*, const TCHAR*) { return FR_DENIED; }
FRESULT f_utime(const TCHAR*, const FILINFO*) { return FR_OK; }
