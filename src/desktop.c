#include "desktop.h"
#include "graphics.h"
#include "mouse.h"
#include "keyboard.h"
#include "fat16.h"
#include "serial.h"
#include "net.h"
#include "ata.h"

typedef unsigned int u32;
typedef unsigned char u8;

enum {
    APP_NONE = 0,
    APP_FILES = 1,
    APP_TERMINAL = 2,
    APP_SETTINGS = 3,
    APP_NETWORK = 4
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
static int file_view_active;
static int file_view_error;
static int file_editing;
static int file_dirty;
static int file_save_error;
static int file_delete_confirm;
static int file_delete_error;
static char opened_file_name[13];
static char file_contents[1024];
static u32 file_contents_size;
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
    graphics_fill(168u, screen_h - 49u, 42u, 40u,
                  rgb(33u, 74u, 118u));
    text(27u, screen_h - 34u, "B", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(78u, screen_h - 34u, "F", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(128u, screen_h - 34u, "T", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(178u, screen_h - 34u, "N", rgb(255u, 255u, 255u),
         rgb(33u, 74u, 118u));
    text(228u, screen_h - 34u, "Q  SHELL",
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
        if (ch == '\0') break;
        if (ch == '\n' || ch == '\r') {
            line[column] = '\0';
            if (column != 0u) {
                if (row < 9u) {
                    char number[3] = { (char)('1' + row), '.', '\0' };
                    text(x - 14u, y + row * 17u, number, fg, bg);
                }
                text(x, y + row * 17u, line, fg, bg);
            }
            ++row;
            column = 0u;
        } else if (column < sizeof(line) - 1u) {
            line[column++] = ch;
        }
    }
    if (column != 0u && row < 13u) {
        line[column] = '\0';
        if (row < 9u) {
            char number[3] = { (char)('1' + row), '.', '\0' };
            text(x - 14u, y + row * 17u, number, fg, bg);
        }
        text(x, y + row * 17u, line, fg, bg);
    }
}


static void open_root_file(u32 selection)
{
    char listing[512];
    char name[13];
    u32 row = 0u;
    u32 column = 0u;
    u32 index;
    fat16_file_t file;
    u32 bytes_read = 0u;

    file_view_active = 0;
    file_view_error = 0;
    file_editing = 0;
    file_dirty = 0;
    file_save_error = 0;
    file_delete_confirm = 0;
    file_delete_error = 0;
    if (!fat16_is_mounted()) {
        file_view_error = 1;
        return;
    }
    if (fat16_list_root(listing, sizeof(listing)) < 0) {
        file_view_error = 2;
        return;
    }

    name[0] = '\0';
    for (index = 0u; index < sizeof(listing); ++index) {
        char ch = listing[index];
        if (ch == '\0') break;
        if (ch == '\n' || ch == '\r') {
            if (row == selection) {
                name[column] = '\0';
                break;
            }
            ++row;
            column = 0u;
        } else if (column < sizeof(name) - 1u) {
            if (ch == '/') {
                file_view_error = 3;
                return;
            }
            name[column++] = ch;
        }
    }

    if (name[0] == '\0' || fat16_find_root(name, &file) != 1) {
        file_view_error = 3;
        return;
    }
    if (file.size >= sizeof(file_contents) ||
        !fat16_read_file(&file, (fat16_u8 *)file_contents,
                         sizeof(file_contents), &bytes_read)) {
        file_view_error = 4;
        return;
    }

    for (index = 0u; index < sizeof(opened_file_name); ++index) {
        opened_file_name[index] = file.name[index];
        if (file.name[index] == '\0') break;
    }
    opened_file_name[sizeof(opened_file_name) - 1u] = '\0';
    file_contents_size = bytes_read;
    file_contents[file_contents_size] = '\0';
    file_view_active = 1;
    file_editing = 0;
    file_dirty = 0;
    file_save_error = 0;
    file_delete_confirm = 0;
    file_delete_error = 0;
    serial_write("BRIGHTOS_DESKTOP_FILE_OPEN_OK\n");
}

static void create_new_file(void)
{
    fat16_file_t existing;
    static const fat16_u8 empty_data[1] = { 0u };

    if (!fat16_is_mounted()) {
        file_view_error = 1;
        return;
    }
    if (fat16_find_root("NEWFILE.TXT", &existing) == 1 ||
        !fat16_write_root_file("NEWFILE.TXT", empty_data, 0u) ||
        fat16_find_root("NEWFILE.TXT", &existing) != 1) {
        file_view_error = 5;
        return;
    }
    opened_file_name[0] = 'N'; opened_file_name[1] = 'E';
    opened_file_name[2] = 'W'; opened_file_name[3] = 'F';
    opened_file_name[4] = 'I'; opened_file_name[5] = 'L';
    opened_file_name[6] = 'E'; opened_file_name[7] = '.';
    opened_file_name[8] = 'T'; opened_file_name[9] = 'X';
    opened_file_name[10] = 'T'; opened_file_name[11] = '\0';
    file_contents_size = 0u;
    file_contents[0] = '\0';
    file_view_active = 1;
    file_editing = 1;
    file_dirty = 0;
    file_save_error = 0;
    file_delete_confirm = 0;
    file_delete_error = 0;
    file_view_error = 0;
    serial_write("BRIGHTOS_DESKTOP_FILE_CREATE_OK\n");
    serial_write("BRIGHTOS_DESKTOP_EDITOR_OPENED\n");
}

static int save_edited_file(void)
{
    fat16_file_t verify_file;
    u8 verify_buffer[1024];
    u32 bytes_read = 0u;
    u32 index;

    if (!fat16_is_mounted() ||
        !fat16_write_root_file(opened_file_name,
                               (const fat16_u8 *)file_contents,
                               file_contents_size) ||
        fat16_find_root(opened_file_name, &verify_file) != 1 ||
        verify_file.size != file_contents_size ||
        !fat16_read_file(&verify_file, verify_buffer, sizeof(verify_buffer),
                         &bytes_read) || bytes_read != file_contents_size) {
        file_save_error = 1;
        serial_write("BRIGHTOS_DESKTOP_FILE_SAVE_FAILED\n");
        return 0;
    }
    for (index = 0u; index < file_contents_size; ++index) {
        if (verify_buffer[index] != (u8)file_contents[index]) {
            file_save_error = 1;
            serial_write("BRIGHTOS_DESKTOP_FILE_SAVE_FAILED\n");
            return 0;
        }
    }
    file_dirty = 0;
    file_save_error = 0;
    serial_write("BRIGHTOS_DESKTOP_FILE_SAVE_READBACK_OK\n");
    return 1;
}

static void draw_file_contents(u32 x, u32 y)
{
    u32 offset = 0u;
    u32 row;
    u32 bg = rgb(24u, 37u, 55u);
    char line[53];

    text(x, y, opened_file_name, rgb(115u, 180u, 244u), bg);
    text(x + 150u, y, file_editing ? "F2: SAVE  B: CLOSE" : "E: EDIT D: DELETE B: BACK",
         rgb(183u, 199u, 220u), bg);
    y += 25u;
    if (file_delete_confirm && !file_editing) {
        text(x, y, "PRESS D AGAIN TO DELETE THIS FILE. B CANCELS.",
             rgb(255u, 211u, 128u), bg);
        y += 20u;
    }
    if (file_delete_error) {
        text(x, y, "DELETE FAILED: FILESYSTEM OR DISK ERROR",
             rgb(255u, 151u, 137u), bg);
        y += 20u;
    }
    if (file_editing) {
        text(x, y, "EDIT MODE: TYPE TEXT, ENTER FOR NEW LINE, BACKSPACE TO DELETE",
             rgb(255u, 211u, 128u), bg);
        y += 20u;
    }
    if (file_save_error) {
        text(x, y, "SAVE FAILED: CHECK DISK SPACE AND FILE NAME",
             rgb(255u, 151u, 137u), bg);
        y += 20u;
    } else if (file_dirty && file_editing) {
        text(x, y, "UNSAVED CHANGES", rgb(255u, 211u, 128u), bg);
        y += 20u;
    }

    if (file_view_error != 0) {
        text(x, y, file_view_error == 1 ? "NO DISK IS MOUNTED" :
             file_view_error == 2 ? "DIRECTORY READ FAILED" :
             file_view_error == 3 ? "FOLDER OR FILE NOT FOUND" :
             file_view_error == 5 ? "NEWFILE.TXT ALREADY EXISTS OR CREATE FAILED" :
             "FILE TOO LARGE OR READ FAILED",
             rgb(255u, 151u, 137u), bg);
        return;
    }

    for (row = 0u; row < 13u && offset < file_contents_size; ++row) {
        u32 column = 0u;
        while (offset < file_contents_size && column < sizeof(line) - 1u) {
            char ch = file_contents[offset++];
            if (ch == '\n') break;
            if (ch == '\r') continue;
            if (ch < 32 || ch > 126) ch = '.';
            line[column++] = ch;
        }
        line[column] = '\0';
        text(x, y + row * 17u, line, rgb(205u, 219u, 238u), bg);
    }
    if (file_contents_size == 0u) {
        text(x, y, "EMPTY FILE", rgb(205u, 219u, 238u), bg);
    } else if (offset < file_contents_size) {
        text(x, y + 13u * 17u, "FILE CONTINUES...", rgb(183u, 199u, 220u), bg);
    }
    if (file_editing) {
        text(x, y + 14u * 17u, "F2 SAVE   B CLOSE EDITOR",
             rgb(115u, 180u, 244u), bg);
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
         active_app == APP_TERMINAL ? "TERMINAL" :
         active_app == APP_NETWORK ? "NETWORK STATUS" : "SYSTEM SETTINGS",
         white, title);
    text(x + window_w - 23u, y + 11u, "X",
         white, rgb(145u, 55u, 65u));

    if (active_app == APP_FILES) {
        if (file_view_active || file_view_error != 0) {
            draw_file_contents(x + 18u, y + 52u);
        } else {
            draw_file_listing(x + 18u, y + 52u);
            text(x + 18u, y + window_h - 28u,
                 "1-9 OPEN FILE   C CREATE NEW TEXT FILE",
                 rgb(183u, 199u, 220u), body);
        }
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
    } else if (active_app == APP_SETTINGS) {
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
        text(x + 18u, y + 178u, "STORAGE:", rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 198u, ata_is_present() ?
             "ATA DEVICE DETECTED" : "NO LEGACY ATA DEVICE",
             white, body);
        text(x + 18u, y + 224u, fat16_is_mounted() ?
             "FAT16 VOLUME MOUNTED" : "NO FAT16 VOLUME",
             white, body);
        text(x + 18u, y + 252u, "NETWORK:", rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 272u, net_hardware_status(), white, body);
        text(x + 18u, y + 298u, net_stack_status(),
             rgb(183u, 199u, 220u), body);
    } else {
        text(x + 18u, y + 54u, "NETWORK HARDWARE",
             rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 84u, net_hardware_status(), white, body);
        text(x + 18u, y + 116u, "PROTOCOL SUPPORT",
             rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 146u, net_stack_status(), white, body);
        text(x + 18u, y + 190u, "RTL8139 / INTEL E1000 ETHERNET",
             white, body);
        text(x + 18u, y + 222u, "POLLING MODE, NO IRQ DEPENDENCY",
             white, body);
        text(x + 18u, y + 248u, "IPv4 ADDRESS", rgb(111u, 185u, 255u), body);
        text(x + 18u, y + 270u, net_ipv4_address(), white, body);
        text(x + 18u, y + 298u, net_stack_status(),
             rgb(183u, 199u, 220u), body);
    }
}

static void redraw(void)
{
    graphics_cursor_reset();
    draw_background();
    draw_desktop_icons();
    if (active_app != APP_NONE) draw_window();
    if (mouse_available) graphics_cursor_update(pointer_x, pointer_y);
}

static void open_app(int app)
{
    active_app = app;
    file_editing = 0;
    file_view_active = 0;
    file_view_error = 0;
    file_delete_confirm = 0;
    file_delete_error = 0;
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
        file_editing = 0;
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
    } else if ((pointer_y >= dock_y && pointer_x < 215u) ||
               inside(pointer_x, pointer_y, 20u, 354u, 80u, 76u)) {
        open_app(APP_NETWORK);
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
    int ui_changed;
    int pointer_moved;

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
    if (graphics_cursor_self_test()) {
        serial_write("BRIGHTOS_CURSOR_SAVE_RESTORE_OK\n");
    } else {
        serial_write("BRIGHTOS_CURSOR_SELFTEST_FAILED\n");
    }
    redraw();
    serial_write("BRIGHTOS_DESKTOP_READY\n");

    for (;;) {
        int key = keyboard_getchar();
        net_poll();
        ui_changed = 0;
        pointer_moved = 0;
        if (!file_editing && (key == 'q' || key == 'Q')) { graphics_cursor_hide(); return; }
        if (!file_editing && (key == 'f' || key == 'F')) {
            open_app(APP_FILES);
            ui_changed = 1;
            serial_write("BRIGHTOS_DESKTOP_FILES_OPENED\n");
        }
        if (active_app == APP_FILES && !file_view_active &&
            (key == 'c' || key == 'C')) {
            create_new_file();
            key = -1;
            ui_changed = 1;
        }
        if (active_app == APP_FILES && !file_view_active &&
            key >= '1' && key <= '9') {
            serial_write("BRIGHTOS_DESKTOP_FILE_SELECT\n");
            open_root_file((u32)(key - '1'));
            ui_changed = 1;
        } else if (active_app == APP_FILES && file_view_active &&
                   file_editing && key == 0xF2) {
            (void)save_edited_file();
            ui_changed = 1;
        } else if (active_app == APP_FILES && file_view_active &&
                   !file_editing && (key == 'd' || key == 'D')) {
            if (!file_delete_confirm) {
                file_delete_confirm = 1;
                file_delete_error = 0;
                serial_write("BRIGHTOS_DESKTOP_FILE_DELETE_CONFIRM\\n");
            } else {
                fat16_file_t verify_file;
                if (fat16_delete_root_file(opened_file_name) &&
                    fat16_find_root(opened_file_name, &verify_file) == 0) {
                    file_view_active = 0;
                    file_delete_confirm = 0;
                    file_delete_error = 0;
                    file_contents_size = 0u;
                    serial_write("BRIGHTOS_DESKTOP_FILE_DELETE_OK\\n");
                } else {
                    file_delete_confirm = 0;
                    file_delete_error = 1;
                    serial_write("BRIGHTOS_DESKTOP_FILE_DELETE_FAILED\\n");
                }
            }
            key = -1;
            ui_changed = 1;
        } else if (active_app == APP_FILES && file_view_active &&
                   !file_editing && file_delete_confirm &&
                   (key == 'b' || key == 'B')) {
            file_delete_confirm = 0;
            ui_changed = 1;
            serial_write("BRIGHTOS_DESKTOP_FILE_DELETE_CANCELLED\\n");
        } else if (active_app == APP_FILES && file_view_active &&
                   !file_editing && (key == 'e' || key == 'E')) {
            file_editing = 1;
            key = -1;
            file_dirty = 0;
            file_save_error = 0;
            file_delete_confirm = 0;
            file_delete_error = 0;
            ui_changed = 1;
            serial_write("BRIGHTOS_DESKTOP_EDITOR_OPENED\\n");
        } else if (active_app == APP_FILES && file_view_active &&
                   file_editing && (key == 'b' || key == 'B')) {
            file_editing = 0;
            ui_changed = 1;
            serial_write("BRIGHTOS_DESKTOP_EDITOR_CLOSED\\n");
        } else if (active_app == APP_FILES && file_view_active &&
                   (key == 'b' || key == 'B')) {
            file_view_active = 0;
            file_view_error = 0;
            file_editing = 0;
            file_delete_confirm = 0;
            ui_changed = 1;
            serial_write("BRIGHTOS_DESKTOP_FILE_VIEW_CLOSED\\n");
        }
        if (active_app == APP_FILES && file_view_active && file_editing && key >= 0) {
            if (key == '\b') {
                if (file_contents_size != 0u) {
                    --file_contents_size;
                    file_contents[file_contents_size] = '\0';
                    file_dirty = 1;
                    file_save_error = 0;
                    ui_changed = 1;
                }
            } else if (key == '\n' || (key >= 32 && key <= 126)) {
                if (file_contents_size < sizeof(file_contents) - 1u) {
                    file_contents[file_contents_size++] = (char)key;
                    file_contents[file_contents_size] = '\0';
                    file_dirty = 1;
                    file_save_error = 0;
                    ui_changed = 1;
                }
            }
        }
        if (!file_editing && (key == 't' || key == 'T')) { open_app(APP_TERMINAL); ui_changed = 1; }
        if (!file_editing && (key == 'n' || key == 'N')) { open_app(APP_NETWORK); ui_changed = 1; }
        if (!file_editing && (key == 's' || key == 'S')) { open_app(APP_SETTINGS); ui_changed = 1; }
        if (!file_editing && (key == 'x' || key == 'X')) { active_app = APP_NONE; ui_changed = 1; }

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
                if ((u32)next_x != pointer_x || (u32)next_y != pointer_y) {
                    pointer_moved = 1;
                }
                pointer_x = (u32)next_x;
                pointer_y = (u32)next_y;

                if (!was_down && is_down) {
                    click_at();
                    ui_changed = 1;
                }
                if (dragging && is_down) {
                    int nx = (int)pointer_x - drag_offset_x;
                    int ny = (int)pointer_y - drag_offset_y;
                    if (nx < 0) nx = 0;
                    if (ny < 34) ny = 34;
                    if (nx + (int)window_w > (int)screen_w)
                        nx = (int)screen_w - (int)window_w;
                    if (ny + (int)window_h > (int)screen_h - 58)
                        ny = (int)screen_h - 58 - (int)window_h;
                    if ((u32)nx != window_x || (u32)ny != window_y) {
                        window_x = (u32)nx;
                        window_y = (u32)ny;
                        ui_changed = 1;
                    }
                }
                if (was_down && !is_down) dragging = 0;
                previous_buttons = event.buttons;
                mouse_result = 1;
            }
        }

        if (ui_changed) {
            redraw();
        } else if (pointer_moved && mouse_available) {
            graphics_cursor_update(pointer_x, pointer_y);
        }
        if (key < 0 && !mouse_result) {
            __asm__ volatile ("hlt");
        }
    }
}
