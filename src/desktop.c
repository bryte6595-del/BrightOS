#include "desktop.h"
#include "graphics.h"
#include "keyboard.h"
#include "shell.h"
#include "pmm.h"
#include "ata.h"
#include "fat16.h"
#include "tasking.h"
#include "interrupts.h"

typedef unsigned int u32;

static u32 color_bg;
static u32 color_panel;
static u32 color_panel_edge;
static u32 color_text;
static u32 color_muted;
static u32 color_accent;
static u32 screen_width;
static u32 screen_height;

static void draw_text_on(u32 x, u32 y, const char *value,
                          u32 foreground, u32 background)
{
    graphics_draw_text(x, y, value, foreground, background);
}

static void draw_text(u32 x, u32 y, const char *value, u32 color)
{
    draw_text_on(x, y, value, color, color_bg);
}

static void draw_number(u32 x, u32 y, u32 value, u32 color)
{
    char digits[11];
    u32 count = 0u;

    if (value == 0u) {
        draw_text(x, y, "0", color);
        return;
    }

    while (value != 0u && count < sizeof(digits)) {
        digits[count++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    while (count > 0u) {
        char character[2];
        character[0] = digits[--count];
        character[1] = '\0';
        graphics_draw_text(x, y, character, color, color_bg);
        x += 8u;
    }
}

static void draw_frame(const char *title, const char *subtitle)
{
    graphics_fill_rect(0u, 0u, screen_width, screen_height, color_bg);
    graphics_fill_rect(0u, 0u, screen_width, 52u, color_panel);
    graphics_fill_rect(0u, 50u, screen_width, 2u, color_accent);
    draw_text_on(24u, 10u, "BRIGHTOS", color_text, color_panel);
    draw_text_on(24u, 30u, title, color_accent, color_panel);
    draw_text(24u, 66u, subtitle, color_muted);
    graphics_fill_rect(0u, screen_height - 30u, screen_width, 30u,
                       color_panel);
    draw_text_on(20u, screen_height - 22u,
                  "BRIGHTOS  |  LEGACY X86  |  KEYBOARD CONTROL",
                  color_muted, color_panel);
}

static void draw_card(u32 x, u32 y, u32 width, u32 height,
                      const char *number, const char *title,
                      const char *description)
{
    graphics_fill_rect(x, y, width, height, color_panel);
    graphics_draw_rect(x, y, width, height, color_panel_edge);
    draw_text_on(x + 14u, y + 14u, number, color_accent, color_panel);
    draw_text_on(x + 14u, y + 48u, title, color_text, color_panel);
    draw_text_on(x + 14u, y + 78u, description, color_muted, color_panel);
}

static void draw_home(void)
{
    u32 gap = 18u;
    u32 left = 24u;
    u32 width = (screen_width - 2u * left - 2u * gap) / 3u;
    u32 y = screen_height / 2u - 72u;
    u32 height = 150u;

    draw_frame("HOME", "A SMALL, DIRECT DESKTOP FOR YOUR COMPUTER");
    draw_card(left, y, width, height, "01", "TERMINAL", "COMMAND SHELL");
    draw_card(left + width + gap, y, width, height,
              "02", "ABOUT", "SYSTEM OVERVIEW");
    draw_card(left + 2u * (width + gap), y, width, height,
              "03", "STORAGE", "DISK STATUS");
    draw_text(24u, y + height + 28u,
              "PRESS 1, 2 OR 3 TO OPEN A SECTION",
              color_text);
    draw_text(24u, y + height + 52u,
              "THE TERMINAL REMAINS THE PRIMARY WORKSPACE",
              color_muted);
}

static void draw_about(void)
{
    draw_frame("ABOUT BRIGHTOS", "ORIGINAL 32-BIT X86 OPERATING SYSTEM");
    draw_text(32u, 112u, "KERNEL: PROTECTED MODE, MULTIBOOT V1", color_text);
    draw_text(32u, 144u, "MEMORY: PAGING AND PHYSICAL FRAME ALLOCATION", color_text);
    draw_text(32u, 176u, "TASKS: PREEMPTIVE SCHEDULER AND RING 3", color_text);
    draw_text(32u, 208u, "STORAGE: ATA PIO AND FAT16 ROOT FILESYSTEM", color_text);
    draw_text(32u, 240u, "INPUT: PS/2 KEYBOARD", color_text);
    draw_text(32u, 288u, "THIS IS AN EARLY DESKTOP SHELL, NOT A FULL GUI", color_accent);
    draw_text(32u, 320u, "WINDOW MANAGEMENT AND MOUSE SUPPORT ARE STILL IN DEVELOPMENT",
              color_muted);
    draw_text(32u, 368u, "PRESS ANY KEY TO RETURN", color_text);
}

static void draw_storage(void)
{
    draw_frame("STORAGE STATUS", "LIVE INFORMATION FROM THE KERNEL");
    draw_text(32u, 116u, "PRIMARY ATA DISK:", color_text);
    draw_text(280u, 116u, ata_is_present() ? "DETECTED" : "NOT DETECTED",
              ata_is_present() ? color_accent : color_muted);
    draw_text(32u, 156u, "SECTOR COUNT:", color_text);
    if (ata_is_present()) {
        draw_number(280u, 156u, ata_sector_count(), color_text);
    } else {
        draw_text(280u, 156u, "N/A", color_muted);
    }
    draw_text(32u, 196u, "FAT16 FILESYSTEM:", color_text);
    draw_text(280u, 196u, fat16_is_mounted() ? "MOUNTED" : "NOT MOUNTED",
              fat16_is_mounted() ? color_accent : color_muted);
    draw_text(32u, 236u, "FILESYSTEM SUPPORT:", color_text);
    draw_text(32u, 268u, "ROOT FILE READ / WRITE, EMPTY ROOT DIRECTORIES",
              color_muted);
    draw_text(32u, 300u, "LIMITS: NO FAT32, LONG NAMES OR DELETE YET",
              color_muted);
    draw_text(32u, 368u, "PRESS ANY KEY TO RETURN", color_text);
}

static void wait_for_key(void)
{
    while (keyboard_getchar() < 0) {
        task_yield();
        __asm__ volatile ("hlt");
    }
}

void desktop_run(void)
{
    int key;

    if (!graphics_is_active()) {
        shell_run();
    }

    screen_width = graphics_width();
    screen_height = graphics_height();
    color_bg = graphics_color_rgb(12u, 18u, 30u);
    color_panel = graphics_color_rgb(24u, 39u, 61u);
    color_panel_edge = graphics_color_rgb(55u, 75u, 103u);
    color_text = graphics_color_rgb(232u, 238u, 247u);
    color_muted = graphics_color_rgb(150u, 168u, 190u);
    color_accent = graphics_color_rgb(55u, 145u, 255u);

    keyboard_init();
    for (;;) {
        draw_home();
        key = -1;
        while (key < 0) {
            key = keyboard_getchar();
            if (key < 0) {
                task_yield();
                __asm__ volatile ("hlt");
            }
        }

        if (key == '1') {
            shell_run();
        } else if (key == '2') {
            draw_about();
            wait_for_key();
        } else if (key == '3') {
            draw_storage();
            wait_for_key();
        }
    }
}
