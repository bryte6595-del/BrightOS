/*
 * BrightOS linear framebuffer console.
 * 32-bit RGB framebuffer only; VGA text remains the fallback.
 */

#include "graphics.h"
#include "serial.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define MULTIBOOT_INFO_FRAMEBUFFER (1u << 12)
#define GRAPHICS_MIN_WIDTH 640u
#define GRAPHICS_MIN_HEIGHT 480u
#define GRAPHICS_MAX_WIDTH 4096u
#define GRAPHICS_MAX_HEIGHT 2160u
#define GRAPHICS_TEXT_COLUMNS 80u
#define GRAPHICS_TEXT_ROWS 25u
#define GRAPHICS_CELL_WIDTH 8u
#define GRAPHICS_CELL_HEIGHT 16u
#define GRAPHICS_TEXT_TOP 40u

struct multiboot_info_framebuffer {
    u32 flags;
    u32 mem_lower;
    u32 mem_upper;
    u32 boot_device;
    u32 cmdline;
    u32 mods_count;
    u32 mods_addr;
    u32 symbols[4];
    u32 mmap_length;
    u32 mmap_addr;
    u32 drives_length;
    u32 drives_addr;
    u32 config_table;
    u32 boot_loader_name;
    u32 apm_table;
    u32 vbe_control_info;
    u32 vbe_mode_info;
    u16 vbe_mode;
    u16 vbe_interface_seg;
    u16 vbe_interface_off;
    u16 vbe_interface_len;
    u32 framebuffer_addr_low;
    u32 framebuffer_addr_high;
    u32 framebuffer_pitch;
    u32 framebuffer_width;
    u32 framebuffer_height;
    u8 framebuffer_bpp;
    u8 framebuffer_type;
    u8 framebuffer_reserved[2];
    u8 red_position;
    u8 red_mask_size;
    u8 green_position;
    u8 green_mask_size;
    u8 blue_position;
    u8 blue_mask_size;
} __attribute__((packed));

_Static_assert(__builtin_offsetof(struct multiboot_info_framebuffer,
                                  framebuffer_addr_low) == 88u,
               "Multiboot framebuffer fields must use v1 offsets");
_Static_assert(__builtin_offsetof(struct multiboot_info_framebuffer,
                                  red_position) == 112u,
               "Multiboot RGB color fields must be naturally aligned");

static volatile u32 *framebuffer;
static u32 framebuffer_width;
static u32 framebuffer_height;
static u32 framebuffer_pitch_pixels;
static u8 red_position;
static u8 red_mask_size;
static u8 green_position;
static u8 green_mask_size;
static u8 blue_position;
static u8 blue_mask_size;
static u32 color_background;
static u32 color_header;
static u32 color_accent;
static u32 color_foreground;
static int active;

static const u8 font5x7[37][5] = {
    {0x00u,0x00u,0x00u,0x00u,0x00u}, /* space */
    {0x7Eu,0x11u,0x11u,0x11u,0x7Eu}, /* A */
    {0x7Fu,0x49u,0x49u,0x49u,0x36u}, /* B */
    {0x3Eu,0x41u,0x41u,0x41u,0x22u}, /* C */
    {0x7Fu,0x41u,0x41u,0x22u,0x1Cu}, /* D */
    {0x7Fu,0x49u,0x49u,0x49u,0x41u}, /* E */
    {0x7Fu,0x09u,0x09u,0x09u,0x01u}, /* F */
    {0x3Eu,0x41u,0x49u,0x49u,0x7Au}, /* G */
    {0x7Fu,0x08u,0x08u,0x08u,0x7Fu}, /* H */
    {0x00u,0x41u,0x7Fu,0x41u,0x00u}, /* I */
    {0x20u,0x40u,0x41u,0x3Fu,0x01u}, /* J */
    {0x7Fu,0x08u,0x14u,0x22u,0x41u}, /* K */
    {0x7Fu,0x40u,0x40u,0x40u,0x40u}, /* L */
    {0x7Fu,0x02u,0x0Cu,0x02u,0x7Fu}, /* M */
    {0x7Fu,0x04u,0x08u,0x10u,0x7Fu}, /* N */
    {0x3Eu,0x41u,0x41u,0x41u,0x3Eu}, /* O */
    {0x7Fu,0x09u,0x09u,0x09u,0x06u}, /* P */
    {0x3Eu,0x41u,0x51u,0x21u,0x5Eu}, /* Q */
    {0x7Fu,0x09u,0x19u,0x29u,0x46u}, /* R */
    {0x46u,0x49u,0x49u,0x49u,0x31u}, /* S */
    {0x01u,0x01u,0x7Fu,0x01u,0x01u}, /* T */
    {0x3Fu,0x40u,0x40u,0x40u,0x3Fu}, /* U */
    {0x1Fu,0x20u,0x40u,0x20u,0x1Fu}, /* V */
    {0x3Fu,0x40u,0x38u,0x40u,0x3Fu}, /* W */
    {0x63u,0x14u,0x08u,0x14u,0x63u}, /* X */
    {0x07u,0x08u,0x70u,0x08u,0x07u}, /* Y */
    {0x61u,0x51u,0x49u,0x45u,0x43u}, /* Z */
    {0x3Eu,0x45u,0x49u,0x51u,0x3Eu}, /* 0 */
    {0x00u,0x21u,0x7Fu,0x01u,0x00u}, /* 1 */
    {0x23u,0x45u,0x49u,0x51u,0x21u}, /* 2 */
    {0x22u,0x41u,0x49u,0x49u,0x36u}, /* 3 */
    {0x0Cu,0x14u,0x24u,0x7Fu,0x04u}, /* 4 */
    {0x72u,0x51u,0x51u,0x51u,0x4Eu}, /* 5 */
    {0x1Eu,0x29u,0x49u,0x49u,0x06u}, /* 6 */
    {0x40u,0x47u,0x48u,0x50u,0x60u}, /* 7 */
    {0x36u,0x49u,0x49u,0x49u,0x36u}, /* 8 */
    {0x30u,0x49u,0x49u,0x4Au,0x3Cu}  /* 9 */
};

static const u8 glyph_dot[5] = {0x00u,0x60u,0x60u,0x00u,0x00u};
static const u8 glyph_comma[5] = {0x00u,0x40u,0x20u,0x00u,0x00u};
static const u8 glyph_colon[5] = {0x00u,0x36u,0x36u,0x00u,0x00u};
static const u8 glyph_semicolon[5] = {0x00u,0x56u,0x36u,0x00u,0x00u};
static const u8 glyph_bang[5] = {0x00u,0x00u,0x5Fu,0x00u,0x00u};
static const u8 glyph_question[5] = {0x02u,0x01u,0x51u,0x09u,0x06u};
static const u8 glyph_dash[5] = {0x08u,0x08u,0x08u,0x08u,0x08u};
static const u8 glyph_underscore[5] = {0x40u,0x40u,0x40u,0x40u,0x40u};
static const u8 glyph_left_paren[5] = {0x00u,0x1Cu,0x22u,0x41u,0x00u};
static const u8 glyph_right_paren[5] = {0x00u,0x41u,0x22u,0x1Cu,0x00u};
static const u8 glyph_slash[5] = {0x20u,0x10u,0x08u,0x04u,0x02u};
static const u8 glyph_plus[5] = {0x08u,0x08u,0x3Eu,0x08u,0x08u};
static const u8 glyph_equal[5] = {0x14u,0x14u,0x14u,0x14u,0x14u};
static const u8 glyph_star[5] = {0x14u,0x08u,0x3Eu,0x08u,0x14u};
static const u8 glyph_percent[5] = {0x63u,0x13u,0x08u,0x64u,0x63u};
static const u8 glyph_hash[5] = {0x14u,0x7Fu,0x14u,0x7Fu,0x14u};
static const u8 glyph_less[5] = {0x08u,0x14u,0x22u,0x41u,0x00u};
static const u8 glyph_greater[5] = {0x41u,0x22u,0x14u,0x08u,0x00u};

static const u8 *glyph_for(char character)
{
    if (character >= 'a' && character <= 'z') {
        character = (char)(character - 'a' + 'A');
    }
    if (character == ' ') {
        return font5x7[0];
    }
    if (character >= 'A' && character <= 'Z') {
        return font5x7[1u + (u32)(character - 'A')];
    }
    if (character >= '0' && character <= '9') {
        return font5x7[27u + (u32)(character - '0')];
    }

    switch (character) {
    case '.': return glyph_dot;
    case ',': return glyph_comma;
    case ':': return glyph_colon;
    case ';': return glyph_semicolon;
    case '!': return glyph_bang;
    case '?': return glyph_question;
    case '-': return glyph_dash;
    case '_': return glyph_underscore;
    case '(': return glyph_left_paren;
    case ')': return glyph_right_paren;
    case '/': return glyph_slash;
    case '+': return glyph_plus;
    case '=': return glyph_equal;
    case '*': return glyph_star;
    case '%': return glyph_percent;
    case '#': return glyph_hash;
    case '<': return glyph_less;
    case '>': return glyph_greater;
    default: return glyph_question;
    }
}

static u32 scale_channel(u8 value, u8 mask_size, u8 position)
{
    u32 maximum;
    u32 scaled;

    if (mask_size == 0u || mask_size > 8u || position >= 32u ||
        (u32)mask_size + (u32)position > 32u) {
        return 0u;
    }

    maximum = (1u << mask_size) - 1u;
    scaled = ((u32)value * maximum + 127u) / 255u;
    return scaled << position;
}

static u32 pack_rgb(u8 red, u8 green, u8 blue)
{
    return scale_channel(red, red_mask_size, red_position) |
           scale_channel(green, green_mask_size, green_position) |
           scale_channel(blue, blue_mask_size, blue_position);
}

static void fill_rect(u32 x, u32 y, u32 width, u32 height, u32 color)
{
    u32 row;
    u32 column;

    if (!active || x >= framebuffer_width || y >= framebuffer_height) {
        return;
    }
    if (width > framebuffer_width - x) {
        width = framebuffer_width - x;
    }
    if (height > framebuffer_height - y) {
        height = framebuffer_height - y;
    }

    for (row = 0u; row < height; ++row) {
        volatile u32 *destination =
            framebuffer + (y + row) * framebuffer_pitch_pixels + x;
        for (column = 0u; column < width; ++column) {
            destination[column] = color;
        }
    }
}

static void draw_char_at(u32 x, u32 y, char character,
                         u32 foreground, u32 background)
{
    const u8 *glyph = glyph_for(character);
    u32 column;
    u32 row;

    fill_rect(x, y, GRAPHICS_CELL_WIDTH, GRAPHICS_CELL_HEIGHT, background);
    for (column = 0u; column < 5u; ++column) {
        for (row = 0u; row < 7u; ++row) {
            if ((glyph[column] & (1u << row)) != 0u) {
                u32 pixel_x = x + 1u + column;
                u32 pixel_y = y + 4u + row;
                if (pixel_x < framebuffer_width &&
                    pixel_y < framebuffer_height) {
                    framebuffer[pixel_y * framebuffer_pitch_pixels +
                                pixel_x] = foreground;
                }
            }
        }
    }
}

static void draw_text(u32 x, u32 y, const char *text,
                      u32 foreground, u32 background)
{
    while (*text != '\0' && x + GRAPHICS_CELL_WIDTH <= framebuffer_width) {
        draw_char_at(x, y, *text, foreground, background);
        x += GRAPHICS_CELL_WIDTH;
        ++text;
    }
}


#define GRAPHICS_CURSOR_WIDTH 11u
#define GRAPHICS_CURSOR_HEIGHT 21u

static u32 cursor_under[GRAPHICS_CURSOR_WIDTH * GRAPHICS_CURSOR_HEIGHT];
static u32 cursor_x;
static u32 cursor_y;
static u32 cursor_saved_width;
static u32 cursor_saved_height;
static int cursor_visible;

void graphics_cursor_reset(void)
{
    cursor_visible = 0;
    cursor_saved_width = 0u;
    cursor_saved_height = 0u;
}


void graphics_cursor_hide(void)
{
    u32 row;
    u32 column;

    if (!active || !cursor_visible) {
        cursor_visible = 0;
        return;
    }

    for (row = 0u; row < cursor_saved_height; ++row) {
        volatile u32 *destination =
            framebuffer + (cursor_y + row) * framebuffer_pitch_pixels +
            cursor_x;
        for (column = 0u; column < cursor_saved_width; ++column) {
            destination[column] =
                cursor_under[row * GRAPHICS_CURSOR_WIDTH + column];
        }
    }
    cursor_visible = 0;
}

void graphics_cursor_update(graphics_u32 x, graphics_u32 y)
{
    u32 row;
    u32 column;
    u32 white;
    u32 dark;

    if (!active || x >= framebuffer_width || y >= framebuffer_height) {
        return;
    }

    if (cursor_visible) {
        for (row = 0u; row < cursor_saved_height; ++row) {
            volatile u32 *destination =
                framebuffer + (cursor_y + row) * framebuffer_pitch_pixels +
                cursor_x;
            for (column = 0u; column < cursor_saved_width; ++column) {
                destination[column] =
                    cursor_under[row * GRAPHICS_CURSOR_WIDTH + column];
            }
        }
    }

    cursor_x = x;
    cursor_y = y;
    cursor_saved_width = framebuffer_width - x;
    if (cursor_saved_width > GRAPHICS_CURSOR_WIDTH) {
        cursor_saved_width = GRAPHICS_CURSOR_WIDTH;
    }
    cursor_saved_height = framebuffer_height - y;
    if (cursor_saved_height > GRAPHICS_CURSOR_HEIGHT) {
        cursor_saved_height = GRAPHICS_CURSOR_HEIGHT;
    }

    for (row = 0u; row < cursor_saved_height; ++row) {
        const volatile u32 *source =
            framebuffer + (y + row) * framebuffer_pitch_pixels + x;
        for (column = 0u; column < cursor_saved_width; ++column) {
            cursor_under[row * GRAPHICS_CURSOR_WIDTH + column] =
                source[column];
        }
    }
    cursor_visible = 1;

    white = pack_rgb(255u, 255u, 255u);
    dark = pack_rgb(8u, 13u, 22u);
    graphics_line(x, y, x, y + 15u, dark);
    graphics_line(x, y, x + 10u, y + 10u, dark);
    graphics_line(x + 10u, y + 10u, x + 6u, y + 11u, dark);
    graphics_line(x + 6u, y + 11u, x + 10u, y + 19u, dark);
    graphics_line(x + 10u, y + 19u, x + 6u, y + 20u, dark);
    graphics_line(x + 6u, y + 20u, x + 2u, y + 12u, dark);
    graphics_line(x + 2u, y + 12u, x, y + 15u, dark);
    graphics_line(x, y, x, y + 14u, white);
    graphics_line(x, y, x + 9u, y + 9u, white);
}


int graphics_cursor_self_test(void)
{
    u32 first_x;
    u32 first_y;
    u32 second_x;
    u32 second_y;
    u32 first_original;
    u32 second_original;
    int restored_first;
    int restored_second;

    if (!active || framebuffer_width < 64u || framebuffer_height < 64u) {
        return 0;
    }

    first_x = framebuffer_width / 2u;
    first_y = framebuffer_height / 2u;
    second_x = first_x + 24u;
    second_y = first_y + 24u;
    if (second_x >= framebuffer_width ||
        second_y >= framebuffer_height) {
        return 0;
    }

    first_original =
        framebuffer[first_y * framebuffer_pitch_pixels + first_x];
    second_original =
        framebuffer[second_y * framebuffer_pitch_pixels + second_x];

    graphics_cursor_update(first_x, first_y);
    graphics_cursor_update(second_x, second_y);
    restored_first =
        framebuffer[first_y * framebuffer_pitch_pixels + first_x] ==
        first_original;

    graphics_cursor_hide();
    restored_second =
        framebuffer[second_y * framebuffer_pitch_pixels + second_x] ==
        second_original;

    return restored_first && restored_second;
}

int graphics_init(graphics_u32 multiboot_info_address)
{
    const struct multiboot_info_framebuffer *info;

    active = 0;
    if (multiboot_info_address == 0u) {
        return 0;
    }

    info = (const struct multiboot_info_framebuffer *)multiboot_info_address;
    if ((info->flags & MULTIBOOT_INFO_FRAMEBUFFER) == 0u ||
        info->framebuffer_addr_high != 0u ||
        info->framebuffer_bpp != 32u ||
        info->framebuffer_type != 1u ||
        info->framebuffer_width < GRAPHICS_MIN_WIDTH ||
        info->framebuffer_height < GRAPHICS_MIN_HEIGHT ||
        info->framebuffer_width > GRAPHICS_MAX_WIDTH ||
        info->framebuffer_height > GRAPHICS_MAX_HEIGHT ||
        (info->framebuffer_pitch & 3u) != 0u ||
        info->framebuffer_pitch < info->framebuffer_width * 4u ||
        info->framebuffer_pitch > 0xFFFFFFFFu / info->framebuffer_height) {
        return 0;
    }

    {
        u32 framebuffer_size =
            info->framebuffer_pitch * info->framebuffer_height;
        if (info->framebuffer_addr_low == 0u ||
            info->framebuffer_addr_low > 0xFFFFFFFFu - framebuffer_size) {
            return 0;
        }
    }

    red_position = info->red_position;
    red_mask_size = info->red_mask_size;
    green_position = info->green_position;
    green_mask_size = info->green_mask_size;
    blue_position = info->blue_position;
    blue_mask_size = info->blue_mask_size;

    /*
     * Some VBE implementations leave the Multiboot red mask empty. Prefer
     * the VBE linear mask fields when present, then use the common xRGB
     * layout as a last-resort 32-bit RGB fallback.
     */
    if (red_mask_size == 0u || green_mask_size == 0u ||
        blue_mask_size == 0u) {
        const u8 *vbe = (const u8 *)info->vbe_mode_info;
        if (vbe != (const u8 *)0 &&
            vbe[54] != 0u && vbe[56] != 0u && vbe[58] != 0u) {
            red_mask_size = vbe[54];
            red_position = vbe[55];
            green_mask_size = vbe[56];
            green_position = vbe[57];
            blue_mask_size = vbe[58];
            blue_position = vbe[59];
        }
    }

    if (red_mask_size == 0u || green_mask_size == 0u ||
        blue_mask_size == 0u) {
        red_position = 16u;
        red_mask_size = 8u;
        green_position = 8u;
        green_mask_size = 8u;
        blue_position = 0u;
        blue_mask_size = 8u;
        serial_write("BRIGHTOS_FRAMEBUFFER_RGB_DEFAULTED\n");
    }

    if (red_mask_size == 0u || green_mask_size == 0u ||
        blue_mask_size == 0u ||
        (u32)red_position + red_mask_size > 32u ||
        (u32)green_position + green_mask_size > 32u ||
        (u32)blue_position + blue_mask_size > 32u) {
        return 0;
    }

    framebuffer = (volatile u32 *)info->framebuffer_addr_low;
    framebuffer_width = info->framebuffer_width;
    framebuffer_height = info->framebuffer_height;
    framebuffer_pitch_pixels = info->framebuffer_pitch / 4u;

    color_background = pack_rgb(12u, 18u, 30u);
    color_header = pack_rgb(24u, 39u, 61u);
    color_accent = pack_rgb(55u, 145u, 255u);
    color_foreground = pack_rgb(232u, 238u, 247u);
    active = 1;
    return 1;
}

int graphics_is_active(void)
{
    return active;
}

int graphics_self_test(void)
{
    volatile u32 *pixel;
    u32 previous;

    if (!active || framebuffer_width == 0u || framebuffer_height == 0u) {
        return 0;
    }

    pixel = framebuffer +
            (framebuffer_height - 1u) * framebuffer_pitch_pixels +
            (framebuffer_width - 1u);
    previous = *pixel;
    *pixel = color_accent;
    if (*pixel != color_accent) {
        *pixel = previous;
        active = 0;
        return 0;
    }
    *pixel = previous;
    return 1;
}

void graphics_console_clear(void)
{
    if (active) {
        fill_rect(0u, GRAPHICS_TEXT_TOP, framebuffer_width,
                  GRAPHICS_TEXT_ROWS * GRAPHICS_CELL_HEIGHT,
                  color_background);
    }
}

void graphics_console_init(void)
{
    if (!active) {
        return;
    }

    fill_rect(0u, 0u, framebuffer_width, framebuffer_height,
              color_background);
    fill_rect(0u, 0u, framebuffer_width, 32u, color_header);
    fill_rect(0u, 31u, framebuffer_width, 2u, color_accent);
    draw_text(12u, 8u, "BRIGHTOS", color_foreground, color_header);
    draw_text(92u, 8u, "LEGACY X86 SYSTEM CONSOLE",
              color_foreground, color_header);
    graphics_console_clear();
}

void graphics_console_putc(graphics_u32 column, graphics_u32 row,
                           char character)
{
    if (!active || column >= GRAPHICS_TEXT_COLUMNS ||
        row >= GRAPHICS_TEXT_ROWS) {
        return;
    }

    draw_char_at(column * GRAPHICS_CELL_WIDTH,
                 GRAPHICS_TEXT_TOP + row * GRAPHICS_CELL_HEIGHT,
                 character, color_foreground, color_background);
}

void graphics_console_scroll(void)
{
    u32 row;
    u32 column;
    u32 first_row = GRAPHICS_TEXT_TOP;
    u32 last_row = GRAPHICS_TEXT_TOP +
                   GRAPHICS_TEXT_ROWS * GRAPHICS_CELL_HEIGHT;

    if (!active || last_row > framebuffer_height) {
        return;
    }

    for (row = first_row; row < last_row - GRAPHICS_CELL_HEIGHT; ++row) {
        volatile u32 *destination =
            framebuffer + row * framebuffer_pitch_pixels;
        volatile u32 *source =
            framebuffer + (row + GRAPHICS_CELL_HEIGHT) *
                          framebuffer_pitch_pixels;
        for (column = 0u; column < framebuffer_width; ++column) {
            destination[column] = source[column];
        }
    }

    fill_rect(0u, last_row - GRAPHICS_CELL_HEIGHT, framebuffer_width,
              GRAPHICS_CELL_HEIGHT, color_background);
}


graphics_u32 graphics_width(void)
{
    return framebuffer_width;
}

graphics_u32 graphics_height(void)
{
    return framebuffer_height;
}

graphics_u32 graphics_color(u8 red, u8 green, u8 blue)
{
    return pack_rgb(red, green, blue);
}

void graphics_fill(graphics_u32 x, graphics_u32 y, graphics_u32 width,
                   graphics_u32 height, graphics_u32 color)
{
    fill_rect(x, y, width, height, color);
}

void graphics_line(graphics_u32 x0, graphics_u32 y0,
                   graphics_u32 x1, graphics_u32 y1,
                   graphics_u32 color)
{
    int x;
    int y;
    int end_x;
    int end_y;
    int dx;
    int sx;
    int dy_abs;
    int dy;
    int sy;
    int error;

    if (!active || framebuffer_width == 0u || framebuffer_height == 0u) {
        return;
    }
    if (x0 >= framebuffer_width) x0 = framebuffer_width - 1u;
    if (x1 >= framebuffer_width) x1 = framebuffer_width - 1u;
    if (y0 >= framebuffer_height) y0 = framebuffer_height - 1u;
    if (y1 >= framebuffer_height) y1 = framebuffer_height - 1u;

    x = (int)x0;
    y = (int)y0;
    end_x = (int)x1;
    end_y = (int)y1;
    dx = end_x >= x ? end_x - x : x - end_x;
    sx = x < end_x ? 1 : -1;
    dy_abs = end_y >= y ? end_y - y : y - end_y;
    dy = -dy_abs;
    sy = y < end_y ? 1 : -1;
    error = dx + dy;

    for (;;) {
        framebuffer[(u32)y * framebuffer_pitch_pixels + (u32)x] = color;
        if (x == end_x && y == end_y) break;
        {
            int twice_error = 2 * error;
            if (twice_error >= dy) {
                error += dy;
                x += sx;
            }
            if (twice_error <= dx) {
                error += dx;
                y += sy;
            }
        }
    }
}

void graphics_text(graphics_u32 x, graphics_u32 y, const char *text,
                   graphics_u32 foreground, graphics_u32 background)
{
    if (active && text != (const char *)0) {
        draw_text(x, y, text, foreground, background);
    }
}
