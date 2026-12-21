#include "desktop.h"
#include "graphics.h"
#include "mouse.h"
#include "keyboard.h"
#include "fat16.h"
#include "serial.h"

typedef unsigned int u32;
typedef unsigned char u8;

enum {
    APP_NONE = 0,
    APP_FILES = 1,
    APP_TERMINAL = 2,
    APP_SETTINGS = 3
};

static u32 screen_w;
static u32 screen_h;
static u32 pointer_x;
static u32 pointer_y;
static u32 window_x;
static u32 window_y;
static u32 window_w;
static u32 window_h;
static int active_app;
static int mouse_available;
static int dragging;
static int drag_offset_x;
static int drag_offset_y;
static u8 previous_buttons;

static u32 rgb(u8 r, u8 g, u8 b)
{
    return graphics_color(r, g, b);
}

static int inside(u32 x, u32 y, u32 left, u32 top, u32 width, u32 height)
{
    return x >= left && y >= top && x - left < width && y - top < height;
}

static void text(u32 x, u32 y, const char *value, u32 fg, u32 bg)
{
    graphics_text(x, y, value, fg, bg);
}

static void draw_background(void)
{
    u32 y;
    u32 band = screen_h / 20u;
    if (band == 0u) band = 1u;

    for (y = 0u; y < screen_h; y += band) {
        u32 blend = (y * 100u) / screen_h;
        u8 red = (u8)(12u + (blend * 8u) / 100u);
        u8 green = (u8)(25u + (blend * 18u) / 100u);
        u8 blue = (u8)(48u + (blend * 22u) / 100u);
        graphics_fill(0u, y, screen_w, band, rgb(red, green, blue));
    }

    /* Layered horizon ridges: restrained shapes, not a pile of gradients. */
    graphics_line(0u, screen_h * 62u / 100u,
                  screen_w * 22u / 100u, screen_h * 37u / 100u,
                  rgb(47u, 76u, 104u));
    graphics_line(screen_w * 22u / 100u, screen_h * 37u / 100u,
                  screen_w * 43u / 100u, screen_h * 64u / 100u,
                  rgb(47u, 76u, 104u));
    graphics_line(screen_w * 43u / 100u, screen_h * 64u / 100u,
                  screen_w * 68u / 100u, screen_h * 34u / 100u,
                  rgb(47u, 76u, 104u));
    graphics_line(screen_w * 68u / 100u, screen_h * 34u / 100u,
                  screen_w, screen_h * 61u / 100u,
                  rgb(47u, 76u, 104u));
    graphics_line(0u, screen_h * 73u / 100u,
                  screen_w * 30u / 100u, screen_h * 53u / 100u,
                  rgb(25u, 48u, 71u));
    graphics_line(screen_w * 30u / 100u, screen_h * 53u / 100u,
                  screen_w * 56u / 100u, screen_h * 76u / 100u,
                  rgb(25u, 48u, 71u));
    graphics_line(screen_w * 56u / 100u, screen_h * 76u / 100u,
                  screen_w * 82u / 100u, screen_h * 50u / 100u,
                  rgb(25u, 48u, 71u));
    graphics_line(screen_w * 82u / 100u, screen_h * 50u / 100u,
                  screen_w, screen_h * 68u / 100u,
                  rgb(25u, 48u, 71u));

    graphics_fill(0u, 0u, screen_w, 32u, rgb(13u, 22u, 36u));
    graphics_fill(0u, 31u, screen_w, 1u, rgb(52u, 137u, 232u));
    text(16u, 9u, "BRIGHTOS", rgb(239u, 245u, 255u),
         rgb(13u, 22u, 36u));
    text(screen_w - 174u, 9u, "SYSTEM DESKTOP",
         rgb(155u, 184u, 218u), rgb(13u, 22u, 36u));

    /* Bottom dock. */
    graphics_fill(0u, screen_h - 58u, screen_w, 58u,
                  rgb(10u, 18u, 31u));
    graphics_fill(0u, screen_h - 58u, screen_w, 1u,
                  rgb(62u, 91u, 124u));
    graphics_fill(18u, screen_h - 49u, 42u, 40u,
                  rgb(33u, 74u, 118u));
    graphics_fill(68u, screen_h - 49u, 42u, 40u,
                  rgb(33u, 74u, 118u));
    graphics_fill(118u, screen_h - 49u, 42u, 40u,
                  rgb(33u, 74u, 118u));
    text(27u, screen_h - 34u, "B", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(78u, screen_h - 34u, "F", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(128u, screen_h - 34u, "T", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(178u, screen_h - 34u, "Q  SHELL",
         rgb(183u, 199u, 220u), rgb(10u, 18u, 31u));
}

static void draw_desktop_icons(void)
{
    const u32 left = 24u;
    const u32 first_y = 78u;
    const u32 gap = 92u;
    u32 tile = 48u;
    u32 i;

    for (i = 0u; i < 3u; ++i) {
        u32 y = first_y + i * gap;
        graphics_fill(left, y, tile, tile, rgb(29u, 57u, 86u));
        graphics_fill(left + 8u, y + 13u, 32u, 23u,
                      rgb(77u, 153u, 221u));
        graphics_fill(left + 8u, y + 9u, 15u, 7u,
                      rgb(118u, 184u, 238u));
        if (i == 0u) {
            text(left + 4u, y + 57u, "FILES",
                 rgb(240u, 246u, 255u), rgb(20u, 39u, 62u));
        } else if (i == 1u) {
            text(left + 4u, y + 57u, "TERMINAL",
                 rgb(240u, 246u, 255u), rgb(20u, 39u, 62u));
        } else {
            text(left + 4u, y + 57u, "SETTINGS",
                 rgb(240u, 246u, 255u), rgb(20u, 39u, 62u));
        }
    }
}

static void draw_file_listing(u32 x, u32 y)
{
    char listing[512];
    char line[48];
    u32 row = 0u;
    u32 column = 0u;
    u32 index;
    int count;
    u32 fg = rgb(205u, 219u, 238u);
    u32 bg = rgb(24u, 37u, 55u);

    text(x, y, "HOME / ROOT FILES", rgb(115u, 180u, 244u), bg);
    y += 24u;
    if (!fat16_is_mounted()) {
        text(x, y, "NO FAT16 DISK IS MOUNTED", fg, bg);
        return;
    }

    count = fat16_list_root(listing, sizeof(listing));
    if (count < 0) {
        text(x, y, "DIRECTORY READ FAILED", rgb(255u, 151u, 137u), bg);
        return;
    }
    if (count == 0) {
        text(x, y, "THIS DIRECTORY IS EMPTY", fg, bg);
        return;
    }

    for (index = 0u; index < sizeof(listing) && row < 13u; ++index) {
        char ch = listing[index];
        if (ch == '\${c}') break;
        if (ch == '\${c}' || ch == '\${c}') {
            line[column] = '\${c}';
            if (column != 0u) text(x, y + row * 17u, line, fg, bg);
            ++row;
            column = 0u;
        } else if (column < sizeof(line) - 1u) {
            line[column++] = ch;
        }
    }
    if (column != 0u && row < 13u) {
        line[column] = '\${c}';
        text(x, y + row * 17u, line, fg, bg);
    }
}

static void draw_window(void)
{
    u32 body = rgb(24u, 37u, 55u);
    u32 title = rgb(25u, 43u, 66u);
    u32 white = rgb(235u, 242u, 252u);
    u32 x = window_x;
    u32 y = window_y;

    graphics_fill(x + 5u, y + 6u, window_w, window_h,
                  rgb(5u, 10u, 18u));
    graphics_fill(x, y, window_w, window_h, body);
    graphics_fill(x, y, window_w, 32u, title);
    graphics_fill(x, y + 31u, window_w, 1u, rgb(55u, 137u, 222u));
    graphics_fill(x + window_w - 30u, y + 5u, 22u, 21u,
                  rgb(145u, 55u, 65u));
    text(x + 12u, y + 10u,
         active_app == APP_FILES ? "FILE MANAGER" :
         active_app == APP_TERMINAL ? "TERMINAL" : "SYSTEM SETTINGS",
         white, title);
    text(x + window_w - 23u, y + 11u, "X",
         white, rgb(145u, 55u, 65u));

    if (active_app == APP_FILES) {
        draw_file_listing(x + 18u, y + 52u);
    } else if (active_app == APP_TERMINAL) {
        text(x + 18u, y + 54u, "BRIGHTOS TEXT SHELL",
             rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 82u, "PRESS Q TO SWITCH TO THE FULL SHELL",
             white, body);
        text(x + 18u, y + 109u, "AVAILABLE COMMANDS:",
             rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 132u, "HELP  MEM  DISK  LS  CAT  WRITE",
             white, body);
        text(x + 18u, y + 155u, "TASKS  PCI  UPTIME  CLEAR",
             white, body);
    } else {
        text(x + 18u, y + 54u, "BRIGHTOS SYSTEM",
             rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 82u, "ARCHITECTURE: 32-BIT X86",
             white, body);
        text(x + 18u, y + 105u, "DISPLAY: LINEAR RGB FRAMEBUFFER",
             white, body);
        text(x + 18u, y + 128u, "INPUT: PS/2 KEYBOARD",
             white, body);
        text(x + 18u, y + 151u, mouse_available ?
             "MOUSE: PS/2 ENABLED" : "MOUSE: KEYBOARD MODE",
             white, body);
        text(x + 18u, y + 184u, "SETTINGS CONTROLS ARE NOT YET IMPLEMENTED",
             rgb(183u, 199u, 220u), body);
    }
}

static void draw_pointer(void)
{
    u32 white = rgb(255u, 255u, 255u);
    u32 dark = rgb(8u, 13u, 22u);
    graphics_line(pointer_x, pointer_y, pointer_x, pointer_y + 15u, dark);
    graphics_line(pointer_x, pointer_y, pointer_x + 10u, pointer_y + 10u, dark);
    graphics_line(pointer_x + 10u, pointer_y + 10u,
                  pointer_x + 6u, pointer_y + 11u, dark);
    graphics_line(pointer_x + 6u, pointer_y + 11u,
                  pointer_x + 10u, pointer_y + 19u, dark);
    graphics_line(pointer_x + 10u, pointer_y + 19u,
                  pointer_x + 6u, pointer_y + 20u, dark);
    graphics_line(pointer_x + 6u, pointer_y + 20u,
                  pointer_x + 2u, pointer_y + 12u, dark);
    graphics_line(pointer_x + 2u, pointer_y + 12u,
                  pointer_x, pointer_y + 15u, dark);
    graphics_line(pointer_x, pointer_y, pointer_x, pointer_y + 14u, white);
    graphics_line(pointer_x, pointer_y, pointer_x + 9u, pointer_y + 9u, white);
}

static void redraw(void)
{
    draw_background();
    draw_desktop_icons();
    if (active_app != APP_NONE) draw_window();
    if (mouse_available) draw_pointer();
}

static void open_app(int app)
{
    active_app = app;
    window_w = screen_w > 620u ? screen_w - 120u : screen_w - 40u;
    if (window_w > 540u) window_w = 540u;
    window_h = screen_h > 500u ? screen_h - 170u : screen_h - 130u;
    if (window_h > 360u) window_h = 360u;
    window_x = (screen_w - window_w) / 2u;
    window_y = 52u;
    dragging = 0;
}

static void click_at(void)
{
    u32 dock_y = screen_h - 58u;

    if (active_app != APP_NONE &&
        inside(pointer_x, pointer_y, window_x + window_w - 30u,
               window_y + 5u, 22u, 21u)) {
        active_app = APP_NONE;
        dragging = 0;
        return;
    }

    if (active_app != APP_NONE &&
        inside(pointer_x, pointer_y, window_x, window_y,
               window_w, 32u)) {
        dragging = 1;
        drag_offset_x = (int)pointer_x - (int)window_x;
        drag_offset_y = (int)pointer_y - (int)window_y;
        return;
    }

    if (pointer_y >= dock_y && pointer_x < 60u) {
        active_app = APP_NONE;
    } else if ((pointer_y >= dock_y && pointer_x < 115u) ||
               inside(pointer_x, pointer_y, 20u, 78u, 60u, 76u)) {
        open_app(APP_FILES);
    } else if ((pointer_y >= dock_y && pointer_x < 165u) ||
               inside(pointer_x, pointer_y, 20u, 170u, 75u, 76u)) {
        open_app(APP_TERMINAL);
    } else if (inside(pointer_x, pointer_y, 20u, 262u, 80u, 76u)) {
        open_app(APP_SETTINGS);
    } else {
        active_app = APP_NONE;
    }
}

void desktop_run(void)
{
    mouse_event_t event;
    int mouse_result;

    screen_w = graphics_width();
    screen_h = graphics_height();
    if (screen_w < 640u || screen_h < 480u) return;

    pointer_x = screen_w / 2u;
    pointer_y = screen_h / 2u;
    active_app = APP_NONE;
    dragging = 0;
    previous_buttons = 0u;
    keyboard_init();
    mouse_available = mouse_init();
    serial_write(mouse_available ? "BRIGHTOS_MOUSE_OK\n" : "BRIGHTOS_MOUSE_UNAVAILABLE\n");
    redraw();
    serial_write("BRIGHTOS_DESKTOP_READY\n");

    for (;;) {
        int key = keyboard_getchar();
        if (key == 'q' || key == 'Q') return;
        if (key == 'f' || key == 'F') open_app(APP_FILES);
        if (key == 't' || key == 'T') open_app(APP_TERMINAL);
        if (key == 's' || key == 'S') open_app(APP_SETTINGS);
        if (key == 'x' || key == 'X') active_app = APP_NONE;

        mouse_result = 0;
        if (mouse_available) {
            while (mouse_read_event(&event)) {
                u8 was_down = (u8)(previous_buttons & 1u);
                u8 is_down = (u8)(event.buttons & 1u);
                int next_x = (int)pointer_x + event.dx;
                int next_y = (int)pointer_y + event.dy;

                if (next_x < 0) next_x = 0;
                if (next_y < 34) next_y = 34;
                if (next_x >= (int)screen_w) next_x = (int)screen_w - 1;
                if (next_y >= (int)screen_h) next_y = (int)screen_h - 1;
                pointer_x = (u32)next_x;
                pointer_y = (u32)next_y;

                if (!was_down && is_down) click_at();
                if (dragging && is_down) {
                    int nx = (int)pointer_x - drag_offset_x;
                    int ny = (int)pointer_y - drag_offset_y;
                    if (nx < 0) nx = 0;
                    if (ny < 34) ny = 34;
                    if (nx + (int)window_w > (int)screen_w)
                        nx = (int)screen_w - (int)window_w;
                    if (ny + (int)window_h > (int)screen_h - 58)
                        ny = (int)screen_h - 58 - (int)window_h;
                    window_x = (u32)nx;
                    window_y = (u32)ny;
                }
                if (was_down && !is_down) dragging = 0;
                previous_buttons = event.buttons;
                mouse_result = 1;
            }
        }

        if (key >= 0 || mouse_result) redraw();
        if (key < 0 && !mouse_result) {
            __asm__ volatile ("hlt");
        }
    }
}
