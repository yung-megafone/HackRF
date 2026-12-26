# How a Mayhem app works

Checked against Mayhem `d2be3bcf` (2026-12-24). Example: `apps/bench_meter/`.

## Three kinds of app

| | Built in | External `.ppma` | Standalone `.ppmp` |
|---|---|---|---|
| Lives in | Flash | SD `APPS/` | SD `APPS/` |
| Radio access | Yes | Yes | **No**, the API has none yet |
| Must match the firmware | Always does | **Yes, exact build** | No, versioned API (now 4) |
| Upstream example | Capture | `external/level` | `standalone/digitalrain` |

The 1 MB image has about 4 KB free, so new code cannot go in flash. Bench Meter needs the radio, so it is a `.ppma`. Use `.ppmp` for a tool that only needs the screen and SD card.

## Two processors

- **M0** runs the UI: your app, widgets, SD card. No floating-point hardware, very little RAM.
- **M4** runs one DSP program at a time, a "baseband image". `baseband::run_image(...)` picks it.

They talk through messages. The M4 measures power and sends `ChannelStatistics`; the app handles it on the M0.

## The files

| File | Role |
|---|---|
| `main.cpp` | Entry point and `application_information_t`: name, icon, colour, menu, which baseband image to bundle |
| `ui_bench_meter.hpp` | The `View`: widgets as members, message handlers |
| `ui_bench_meter.cpp` | Behaviour |
| `meter_stats.hpp` | Arithmetic with no Mayhem headers, so it has PC unit tests |
| `tier.txt` | `0` = never compiled into flash |

## The life of a view

1. `initialize_app` calls `nav.push<BenchMeterView>()`.
2. Members are constructed **in declaration order**. `RxRadioState` comes first so the radio has defaults before saved settings load.
3. The constructor calls `add_children({...})`. A widget missing from that list is never drawn.
4. `focus()` picks the first focused widget. Without one the buttons do nothing.
5. Input goes to the focused widget, then up its parents until something returns `true`.
6. Changing a widget calls `set_dirty()`; the framework calls `paint()` on the next frame. Never draw from a handler.
7. The destructor must stop what it started: `receiver_model.disable()`, `baseband::shutdown()`, signal tokens.

`PowerBar` is a complete custom widget: a rectangle, `set()` that marks it dirty, `paint()` that draws.

Position with `UI_POS_X(col)` and `UI_POS_Y(row)`. Characters are 8x16 pixels, so the screen is 30 columns by 19 rows below the title bar.

## Make your own

```sh
cp -r apps/bench_meter apps/my_app
```

1. Rename the files, the namespace `bench_meter`, and in `main.cpp` both the section `.external_app.app_my_app.application_information` and the variable `_application_information_my_app`. The namespace and the section name must match: the linker sorts code into apps by that name.
2. `make -C host-ui APP=my_app`, then `cd host-ui && python3 viewer.py build/my_app`. The linker names anything `hal.cpp` still needs a stub for.
3. `tools/build.sh`. `tools/overlay.py` registers every folder in `apps/`.

Limits: 32 KB per app including constants, no exceptions, avoid `float`, avoid allocating in a loop.

## When you must reflash

A `.ppma` calls fixed addresses in the firmware it was linked with. If your app uses a firmware function that nothing else used, the linker adds it and every address after it moves. Adding Bench Meter changed the image by 56 bytes.

The loader only compares a version hash, and `build.sh` keeps that constant so apps stay loadable. It therefore cannot catch a moved address. This does:

```sh
tools/reflash_check.py record   # right after flashing
tools/reflash_check.py check    # after each rebuild
```

"Unchanged" means copy only your `.ppma`. "CHANGED" means flash again and replace all the apps.

## What the PC build does not show

It compiles Mayhem's real widget, font, theme and receiver-field code, so layout, focus and logic are real. It does not model the radio, the M4, RAM limits, stack size, timing, touch calibration or scrolling. Not stubbed yet: file browser, waterfall, frequency manager (Load/Save on the keypad exits). Test on the device before trusting an app.

Upstream only accepts pull requests that were tested on physical hardware, and says so explicitly for AI-assisted code (`AGENT.md`).
