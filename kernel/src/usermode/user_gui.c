#include "user_syscall.h"

typedef unsigned char u8;
typedef signed char i8;
typedef unsigned int u32;
typedef signed int i32;
typedef unsigned long long u64;

#define LOG_ROWS 48
#define MAX_COLUMNS 160
#define MAX_INPUT 128

#define APP_COUNT 15
#define APP_SEARCH_MAX 64
#define APP_CARD_HEIGHT 88
#define APP_WINDOW_MAX 5
#define APP_WINDOW_WIDTH 480
#define APP_WINDOW_HEIGHT 340
#define APP_WINDOW_TITLE_HEIGHT 32
#define SNAKE_CAPACITY 512
#define EDITOR_CAPACITY 512
#define BROWSER_URL_MAX 96
#define BROWSER_HISTORY_MAX 8
#define BROWSER_PAGE_CAP 131072
#define BROWSER_LINK_MAX 24
#define BROWSER_CHAT_CAP 8
#define BROWSER_CHAT_LEN 80
#define BROWSER_VIDEO_W 160
#define BROWSER_VIDEO_H 120

enum snake_direction {
    SNAKE_UP,
    SNAKE_RIGHT,
    SNAKE_DOWN,
    SNAKE_LEFT
};

struct app_window {
    u32 app_id;
    u32 x;
    u32 y;
    u32 width;
    u32 height;
    u32 visible;
    u32 maximized;
    u32 saved_x;
    u32 saved_y;
    u32 saved_width;
    u32 saved_height;
    u32 angle;
    u32 paused;
    u32 snake_x[SNAKE_CAPACITY];
    u32 snake_y[SNAKE_CAPACITY];
    u32 snake_columns;
    u32 snake_rows;
    u32 snake_length;
    u32 snake_head;
    u32 snake_food_x;
    u32 snake_food_y;
    u32 snake_direction;
    u32 snake_started;
    u32 snake_game_over;
    u64 random_state;
    u64 next_update;
    char editor[EDITOR_CAPACITY];
    u32 editor_length;
    char browser_url[BROWSER_URL_MAX];
    u32 browser_url_length;
    u32 browser_focus;
    char browser_history[BROWSER_HISTORY_MAX][BROWSER_URL_MAX];
    u32 browser_history_count;
    u32 browser_history_pos;
    char *browser_page;
    u32 browser_page_len;
    u32 browser_scroll;
    u32 browser_status;
    char browser_link_urls[BROWSER_LINK_MAX][BROWSER_URL_MAX];
    u32 browser_link_x[BROWSER_LINK_MAX];
    u32 browser_link_y[BROWSER_LINK_MAX];
    u32 browser_link_w[BROWSER_LINK_MAX];
    u32 browser_link_h[BROWSER_LINK_MAX];
    u32 browser_link_count;
    u32 browser_video_playing;
    u32 browser_video_relay;
    u32 browser_video_frame;
    u32 browser_speed_kbps;
    u32 browser_speed_ms;
    u32 *browser_video_pixels;
    char browser_chat_lines[BROWSER_CHAT_CAP][BROWSER_CHAT_LEN];
    u32 browser_chat_count;
    char browser_chat_input[BROWSER_CHAT_LEN];
    u32 browser_chat_input_len;
};

struct theme_palette {
    u32 text;
    u32 accent;
    u32 desktop;
    u32 dock;
    u32 window;
    u32 title;
    u32 border;
    u32 icon;
    u32 close;
    u32 selected;
};

struct app_info {
    u32 id;
    u32 color;
    const char *name;
};

static const struct app_info apps[APP_COUNT] = {
    {USER_APP_TERMINAL, 0x477CA6, "Terminal"},
    {USER_APP_SNAKE, 0x3D9B6D, "Snake"},
    {USER_APP_PONG, 0x4389C1, "Pong"},
    {USER_APP_TETRIS, 0xB45B7A, "Tetris"},
    {USER_APP_3D, 0x8B6AC4, "3D Demo"},
    {USER_APP_KEYBOARD, 0x4C8C8A, "Keyboard"},
    {USER_APP_EDITOR, 0xB18C46, "Editor"},
    {USER_APP_FASTFETCH, 0x5886A8, "Fastfetch"},
    {USER_APP_PARTICLE, 0x50A8D8, "Particle Sim"},
    {USER_APP_LIFE, 0x61B56E, "Game of Life"},
    {USER_APP_PHYSICS, 0xD18B4E, "Physics Sandbox"},
    {USER_APP_CALCULATOR, 0x8C70C0, "Calculator"},
    {USER_APP_THEMES, 0xA96892, "Themes"},
    {USER_APP_DOOM, 0xA34C45, "Doom"},
    {USER_APP_BROWSER, 0x3A8FD6, "Browser"},
};

static const struct theme_palette dark_theme = {
    0xFFFFFF, 0x7CFC9A, 0x101A28, 0x233349, 0x0B1119,
    0x29435D, 0x58718A, 0x477CA6, 0xA04450, 0x29435D};
static const struct theme_palette light_theme = {
    0x17202A, 0x126B40, 0xDCE7F0, 0xB7C7D8, 0xF5F8FC,
    0xB5CDE3, 0x71879B, 0x5486B0, 0xBD4A54, 0xCBDCF0};
static u32 saved_theme_mode;
static u32 saved_theme_seed = 0x7A4D21;

static inline u64 syscall6(u64 number, u64 arg1, u64 arg2, u64 arg3,
                           u64 arg4, u64 arg5, u64 arg6) {
    register u64 rax __asm__("rax") = number;
    register u64 rdi __asm__("rdi") = arg1;
    register u64 rsi __asm__("rsi") = arg2;
    register u64 rdx __asm__("rdx") = arg3;
    register u64 rcx __asm__("rcx") = arg4;
    register u64 r8 __asm__("r8") = arg5;
    register u64 r9 __asm__("r9") = arg6;
    __asm__ volatile("int $0x80"
                     : "+a"(rax), "+d"(rdx)
                     : "D"(rdi), "S"(rsi), "c"(rcx), "r"(r8), "r"(r9)
                     : "memory", "cc");
    return rax;
}

static inline void syscall_exit(void) {
    (void)syscall6(USER_SYSCALL_EXIT, 0, 0, 0, 0, 0, 0);
    for (;;) {
        __asm__ volatile("pause");
    }
}

static void fill_rect(u32 x, u32 y, u32 width, u32 height, u32 color) {
    (void)syscall6(USER_SYSCALL_FILL_RECT, x, y, width, height, color, 0);
}

static void draw_text(u32 x, u32 y, const char *text, u32 length, u32 color,
                      u32 background) {
    (void)syscall6(USER_SYSCALL_DRAW_TEXT, x, y, (u64)text, length, color,
                   background);
}

static void show_cursor(i32 x, i32 y) {
    (void)syscall6(USER_SYSCALL_CURSOR_SHOW, (u32)x, (u32)y, 0, 0, 0, 0);
}

static void hide_cursor(void) {
    (void)syscall6(USER_SYSCALL_CURSOR_HIDE, 0, 0, 0, 0, 0, 0);
}

static void present_frame(void) {
    (void)syscall6(USER_SYSCALL_FPS_FRAME, 0, 0, 0, 0, 0, 0);
}

static u64 uptime_milliseconds(void) {
    return syscall6(USER_SYSCALL_GET_TIME, 0, 0, 0, 0, 0, 0);
}

static u32 net_ready(void) {
    return (u32)syscall6(USER_SYSCALL_NET_READY, 0, 0, 0, 0, 0, 0);
}

static u32 http_get(const char *url, char *out, u64 cap, u64 *out_len) {
    return syscall6(USER_SYSCALL_HTTP_GET, (u64)url, (u64)out, cap,
                    (u64)out_len, 0, 0) == 0;
}

static void blit_rect(const u32 *pixels, u32 dst_x, u32 dst_y, u32 w, u32 h) {
    (void)syscall6(USER_SYSCALL_BLIT_RECT, (u64)pixels, dst_x, dst_y, w, h, 0);
}

static u64 mem_alloc(u64 bytes) {
    return syscall6(USER_SYSCALL_MEMORY_ALLOCATE, bytes, 0, 0, 0, 0, 0);
}

static u32 input_equals(const char *input, const char *value) {
    u32 index = 0;
    while (value[index] && input[index] == value[index]) {
        index++;
    }
    return value[index] == '\0' && input[index] == '\0';
}

static char lowercase_ascii(char value) {
    return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

static u32 app_matches(u32 app_index, const char *query, u32 query_length) {
    if (query_length == 0) {
        return 1;
    }
    const char *name = apps[app_index].name;
    for (u32 start = 0; name[start]; start++) {
        u32 offset = 0;
        while (offset < query_length && name[start + offset] &&
               lowercase_ascii(name[start + offset]) ==
                   lowercase_ascii(query[offset])) {
            offset++;
        }
        if (offset == query_length) {
            return 1;
        }
    }
    return 0;
}

static u32 filtered_app_count(const char *query, u32 query_length) {
    u32 count = 0;
    for (u32 index = 0; index < APP_COUNT; index++) {
        count += app_matches(index, query, query_length);
    }
    return count;
}

static u32 filtered_app_at(const char *query, u32 query_length,
                           u32 position) {
    for (u32 index = 0; index < APP_COUNT; index++) {
        if (app_matches(index, query, query_length)) {
            if (position == 0) {
                return index;
            }
            position--;
        }
    }
    return APP_COUNT;
}

static u32 next_random(u32 *state) {
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

static void select_theme(struct theme_palette *theme, u32 mode, u32 seed) {
    saved_theme_mode = mode;
    saved_theme_seed = seed;
    if (mode == 0) {
        *theme = dark_theme;
    } else if (mode == 1) {
        *theme = light_theme;
    } else {
        if (seed == 0) seed = 0xA341316C;
        theme->desktop = next_random(&seed) & 0xFFFFFF;
        theme->dock = next_random(&seed) & 0xFFFFFF;
        theme->window = next_random(&seed) & 0xFFFFFF;
        theme->title = next_random(&seed) & 0xFFFFFF;
        theme->border = next_random(&seed) & 0xFFFFFF;
        theme->icon = next_random(&seed) & 0xFFFFFF;
        theme->accent = next_random(&seed) & 0xFFFFFF;
        theme->close = next_random(&seed) & 0xFFFFFF;
        theme->selected = next_random(&seed) & 0xFFFFFF;
        theme->text = next_random(&seed) & 0xFFFFFF;
    }
}

static u32 app_is_windowed(u32 app_id) {
    return app_id == USER_APP_SNAKE || app_id == USER_APP_3D ||
           app_id == USER_APP_EDITOR || app_id == USER_APP_FASTFETCH ||
           app_id == USER_APP_BROWSER;
}

static u32 select_app(u32 position, const char *query, u32 query_length) {
    u32 app_index = filtered_app_at(query, query_length, position);
    if (app_index >= APP_COUNT) {
        return APP_COUNT;
    }
    return apps[app_index].id;
}

static void clear_log(char log[LOG_ROWS][MAX_COLUMNS], u32 *line_count,
                      u32 *column) {
    for (u32 row = 0; row < LOG_ROWS; row++) {
        for (u32 col = 0; col < MAX_COLUMNS; col++) {
            log[row][col] = '\0';
        }
    }
    *line_count = 1;
    *column = 0;
}

static void append_char(char log[LOG_ROWS][MAX_COLUMNS], u32 *line_count,
                        u32 *column, char character) {
    if (character == '\r') {
        return;
    }
    if (character == '\n') {
        if (*line_count < LOG_ROWS) {
            (*line_count)++;
        } else {
            for (u32 row = 1; row < LOG_ROWS; row++) {
                for (u32 col = 0; col < MAX_COLUMNS; col++) {
                    log[row - 1][col] = log[row][col];
                }
            }
            for (u32 col = 0; col < MAX_COLUMNS; col++) {
                log[LOG_ROWS - 1][col] = '\0';
            }
        }
        *column = 0;
        return;
    }
    if (*column + 1 >= MAX_COLUMNS) {
        append_char(log, line_count, column, '\n');
    }
    log[*line_count - 1][(*column)++] = character;
    log[*line_count - 1][*column] = '\0';
}

static void append_text(char log[LOG_ROWS][MAX_COLUMNS], u32 *line_count,
                        u32 *column, const char *text, u32 length) {
    for (u32 index = 0; index < length; index++) {
        append_char(log, line_count, column, text[index]);
    }
}

struct drawer_geometry {
    u32 x;
    u32 y;
    u32 width;
    u32 height;
    u32 columns;
    u32 first_row;
    u32 visible_rows;
    u32 results_y;
    u32 card_width;
};

static u32 min_u32(u32 left, u32 right) {
    return left < right ? left : right;
}

static struct drawer_geometry get_drawer_geometry(u32 screen_width,
                                                   u32 screen_height,
                                                   u32 dock_height,
                                                   u32 selected,
                                                   u32 result_count) {
    struct drawer_geometry geometry;
    geometry.width = min_u32(screen_width - 32, 560);
    geometry.height = min_u32(screen_height - dock_height - 32, 680);
    geometry.x = (screen_width - geometry.width) / 2;
    geometry.y = 16;
    geometry.columns = (geometry.width - 24) / 146;
    if (geometry.columns == 0) {
        geometry.columns = 1;
    }
    if (geometry.columns > 3) {
        geometry.columns = 3;
    }
    geometry.card_width = (geometry.width - 24) / geometry.columns;
    geometry.results_y = geometry.y + 78;
    geometry.visible_rows = (geometry.height - 86) / APP_CARD_HEIGHT;
    if (geometry.visible_rows == 0) {
        geometry.visible_rows = 1;
    }

    u32 total_rows = (result_count + geometry.columns - 1) / geometry.columns;
    u32 selected_row = selected / geometry.columns;
    geometry.first_row = 0;
    if (total_rows > geometry.visible_rows &&
        selected_row >= geometry.visible_rows) {
        geometry.first_row = selected_row - geometry.visible_rows + 1;
    }
    if (geometry.first_row + geometry.visible_rows > total_rows &&
        total_rows > geometry.visible_rows) {
        geometry.first_row = total_rows - geometry.visible_rows;
    }
    return geometry;
}

static void draw_app_icon(const struct theme_palette *theme, u32 app_id,
                          u32 x, u32 y, u32 size, u32 color) {
    fill_rect(x, y, size, size, color);
    u32 unit = size / 8;
    if (unit == 0) unit = 1;
    if (app_id == USER_APP_TERMINAL) {
        fill_rect(x + unit, y + unit, size - 2 * unit, size - 2 * unit,
                  theme->window);
        draw_text(x + 2 * unit, y + 3 * unit, ">_", 2, theme->accent,
                  theme->window);
    } else if (app_id == USER_APP_SNAKE) {
        fill_rect(x + unit, y + 3 * unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 3 * unit, y + 3 * unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 5 * unit, y + 3 * unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 6 * unit, y + 3 * unit, unit, unit, color);
    } else if (app_id == USER_APP_PONG) {
        fill_rect(x + 2 * unit, y + unit, unit, 6 * unit, theme->text);
        fill_rect(x + 5 * unit, y + 4 * unit, unit, unit, theme->text);
        fill_rect(x + 6 * unit, y + unit, unit, 6 * unit, theme->text);
    } else if (app_id == USER_APP_TETRIS) {
        fill_rect(x + 2 * unit, y + unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 4 * unit, y + 3 * unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 2 * unit, y + 5 * unit, 2 * unit, 2 * unit, theme->text);
    } else if (app_id == USER_APP_3D) {
        fill_rect(x + 2 * unit, y + 2 * unit, 4 * unit, 4 * unit,
                  theme->window);
        fill_rect(x + unit, y + unit, 4 * unit, unit, theme->text);
        fill_rect(x + unit, y + unit, unit, 4 * unit, theme->text);
        fill_rect(x + 5 * unit, y + 2 * unit, unit, 4 * unit, theme->text);
        fill_rect(x + 2 * unit, y + 6 * unit, 4 * unit, unit, theme->text);
    } else if (app_id == USER_APP_KEYBOARD) {
        for (u32 row = 0; row < 3; row++) {
            for (u32 column = 0; column < 4; column++) {
                fill_rect(x + unit + column * 2 * unit,
                          y + 2 * unit + row * 2 * unit, unit, unit,
                          theme->text);
            }
        }
    } else if (app_id == USER_APP_EDITOR) {
        fill_rect(x + 2 * unit, y + unit, 4 * unit, 6 * unit, theme->window);
        for (u32 row = 0; row < 4; row++) {
            fill_rect(x + 3 * unit, y + 2 * unit + row * unit, 2 * unit, 1,
                      theme->text);
        }
    } else if (app_id == USER_APP_PARTICLE) {
        fill_rect(x + unit, y + 5 * unit, unit, unit, theme->text);
        fill_rect(x + 3 * unit, y + 3 * unit, unit, unit, theme->text);
        fill_rect(x + 5 * unit, y + unit, unit, unit, theme->text);
    } else if (app_id == USER_APP_LIFE) {
        for (u32 row = 2; row < 6; row++) {
            for (u32 column = 2; column < 6; column++) {
                if ((row + column) % 2 == 0) {
                    fill_rect(x + row * unit, y + column * unit, unit, unit,
                              theme->text);
                }
            }
        }
    } else if (app_id == USER_APP_PHYSICS) {
        fill_rect(x + 2 * unit, y + unit, 2 * unit, 2 * unit, theme->text);
        fill_rect(x + 4 * unit, y + 4 * unit, 2 * unit, 2 * unit, theme->text);
    } else if (app_id == USER_APP_CALCULATOR) {
        draw_text(x + 2 * unit, y + 2 * unit, "+", 1, theme->text, color);
    } else if (app_id == USER_APP_THEMES) {
        fill_rect(x + unit, y + 2 * unit, 2 * unit, 4 * unit, theme->text);
        fill_rect(x + 3 * unit, y + 2 * unit, 2 * unit, 4 * unit,
                  theme->accent);
        fill_rect(x + 5 * unit, y + 2 * unit, 2 * unit, 4 * unit,
                  theme->border);
    } else if (app_id == USER_APP_DOOM) {
        fill_rect(x + unit, y + unit, 6 * unit, 6 * unit, theme->window);
        fill_rect(x + 2 * unit, y + 2 * unit, unit, unit, theme->close);
        fill_rect(x + 5 * unit, y + 2 * unit, unit, unit, theme->close);
        fill_rect(x + 3 * unit, y + 5 * unit, 2 * unit, unit, theme->accent);
    } else if (app_id == USER_APP_BROWSER) {
        fill_rect(x + unit, y + unit, 6 * unit, 6 * unit, theme->window);
        fill_rect(x + 2 * unit, y + 2 * unit, 4 * unit, unit, theme->accent);
        fill_rect(x + 2 * unit, y + 4 * unit, 4 * unit, unit, theme->text);
        fill_rect(x + 3 * unit, y + 2 * unit, unit, 4 * unit, theme->accent);
    } else {
        draw_text(x + 2 * unit, y + 2 * unit, "F", 1, theme->text, color);
    }
}

static void draw_app_drawer(const struct theme_palette *theme,
                            u32 screen_width, u32 screen_height,
                            u32 dock_height, const char *query,
                            u32 query_length, u32 selected) {
    u32 result_count = filtered_app_count(query, query_length);
    struct drawer_geometry geometry =
        get_drawer_geometry(screen_width, screen_height, dock_height,
                            selected, result_count);
    fill_rect(geometry.x - 2, geometry.y - 2, geometry.width + 4,
              geometry.height + 4, theme->border);
    fill_rect(geometry.x, geometry.y, geometry.width, geometry.height,
              theme->window);
    draw_text(geometry.x + 12, geometry.y + 10, "Applications", 12,
              theme->text, theme->window);

    u32 search_x = geometry.x + 8;
    u32 search_y = geometry.y + 36;
    u32 search_width = geometry.width - 16;
    fill_rect(search_x, search_y, search_width, 28, theme->title);
    if (query_length == 0) {
        draw_text(search_x + 8, search_y + 6, "Search apps...", 13,
                  theme->text, theme->title);
    } else {
        draw_text(search_x + 8, search_y + 6, query, query_length, theme->text,
                  theme->title);
        draw_text(search_x + 8 + query_length * 8, search_y + 6, "_", 1,
                  theme->accent, theme->title);
    }

    if (result_count == 0) {
        draw_text(geometry.x + 12, geometry.results_y + 12,
                  "No matching apps", 16, theme->text, theme->window);
        return;
    }

    for (u32 row = 0; row < geometry.visible_rows; row++) {
        for (u32 column = 0; column < geometry.columns; column++) {
            u32 row_index = geometry.first_row + row;
            u32 position = row_index * geometry.columns + column;
            if (position >= result_count) {
                break;
            }
            u32 app_index = filtered_app_at(query, query_length, position);
            if (app_index >= APP_COUNT) {
                continue;
            }
            u32 card_x = geometry.x + 8 + column * geometry.card_width;
            u32 card_y = geometry.results_y + row * APP_CARD_HEIGHT;
            u32 card_width = geometry.card_width - 4;
            if (position == selected) {
                fill_rect(card_x, card_y, card_width, APP_CARD_HEIGHT - 4,
                          theme->selected);
            }
            u32 icon_size = 40;
            draw_app_icon(theme, apps[app_index].id,
                          card_x + (card_width - icon_size) / 2, card_y + 4,
                          icon_size, apps[app_index].color);
            u32 name_length = 0;
            while (apps[app_index].name[name_length]) {
                name_length++;
            }
            u32 text_x = card_x + (card_width - name_length * 8) / 2;
            draw_text(text_x, card_y + 52, apps[app_index].name, name_length,
                      theme->text, position == selected ? theme->selected
                                                        : theme->window);
        }
    }
}

static void draw_terminal_window(
    const struct theme_palette *theme, u32 title_height, u32 window_x,
    u32 window_y, u32 window_width, u32 window_height,
    char log[LOG_ROWS][MAX_COLUMNS], u32 line_count, const char *input,
    u32 input_length) {
    fill_rect(window_x - 2, window_y - 2, window_width + 4, window_height + 4,
              theme->border);
    fill_rect(window_x, window_y, window_width, window_height, theme->window);
    fill_rect(window_x, window_y, window_width, title_height, theme->title);
    draw_text(window_x + 12, window_y + 8, "Terminal", 8, theme->text,
              theme->title);

    u32 button_y = window_y + 6;
    u32 minimize_x = window_x + window_width - 82;
    u32 maximize_x = window_x + window_width - 56;
    u32 close_x = window_x + window_width - 30;
    fill_rect(minimize_x, button_y, 22, 20, theme->icon);
    fill_rect(maximize_x, button_y, 22, 20, theme->icon);
    fill_rect(close_x, button_y, 22, 20, theme->close);
    fill_rect(minimize_x + 6, button_y + 14, 10, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 4, 12, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 14, 12, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 4, 2, 12, theme->text);
    fill_rect(maximize_x + 15, button_y + 4, 2, 12, theme->text);
    for (u32 offset = 0; offset < 8; offset++) {
        fill_rect(close_x + 7 + offset, button_y + 5 + offset, 2, 2,
                  theme->text);
        fill_rect(close_x + 7 + offset, button_y + 12 - offset, 2, 2,
                  theme->text);
    }

    u32 columns = (window_width - 24) / 8;
    if (columns > MAX_COLUMNS - 1) {
        columns = MAX_COLUMNS - 1;
    }
    u32 rows = (window_height - title_height - 24) / 16;
    if (rows > LOG_ROWS) {
        rows = LOG_ROWS;
    }
    u32 content_x = window_x + 12;
    u32 content_y = window_y + title_height + 8;
    u32 visible_lines = line_count < rows ? line_count : rows;
    u32 first = line_count - visible_lines;
    for (u32 line = 0; line < visible_lines; line++) {
        u32 length = 0;
        while (length < columns && log[first + line][length]) {
            length++;
        }
        draw_text(content_x, content_y + line * 16, log[first + line], length,
                  theme->text, theme->window);
    }

    u32 prompt_y = content_y + visible_lines * 16;
    if (visible_lines >= rows) {
        prompt_y = content_y + (rows - 1) * 16;
    }
    draw_text(content_x, prompt_y, ">", 1, theme->accent, theme->window);
    draw_text(content_x + 16, prompt_y, input, input_length, theme->text,
              theme->window);
    if (input_length + 2 < columns) {
        draw_text(content_x + (input_length + 2) * 8, prompt_y, "_", 1,
                  theme->accent, theme->window);
    }
}

static void draw_drag_outline(const struct theme_palette *theme,
                              u32 title_height, u32 window_x, u32 window_y,
                              u32 window_width, u32 window_height) {
    u32 frame_x = window_x > 2 ? window_x - 2 : 0;
    u32 frame_y = window_y > 2 ? window_y - 2 : 0;
    u32 frame_right = window_x + window_width + 2;
    u32 frame_bottom = window_y + window_height + 2;
    fill_rect(frame_x, frame_y, frame_right - frame_x, 2, theme->border);
    fill_rect(frame_x, frame_y, 2, frame_bottom - frame_y, theme->border);
    fill_rect(frame_right - 2, frame_y, 2, frame_bottom - frame_y,
              theme->border);
    fill_rect(frame_x, frame_bottom - 2, frame_right - frame_x, 2,
              theme->border);
    fill_rect(window_x, window_y, window_width, title_height, theme->title);
    draw_text(window_x + 12, window_y + 8, "Terminal", 8, theme->text,
              theme->title);
}

static const char *app_window_title(u32 app_id, u32 *length) {
    for (u32 index = 0; index < APP_COUNT; index++) {
        if (apps[index].id == app_id) {
            *length = 0;
            while (apps[index].name[*length]) {
                (*length)++;
            }
            return apps[index].name;
        }
    }
    *length = 0;
    return "App";
}

static void draw_app_pixel(const struct app_window *window, u32 x, u32 y,
                           u32 color) {
    u32 left = window->x + 12;
    u32 top = window->y + APP_WINDOW_TITLE_HEIGHT + 48;
    if (x < window->width - 24 && y < window->height - 64) {
        fill_rect(left + x, top + y, 1, 1, color);
    }
}

static i32 app_sine(u32 degrees) {
    degrees %= 360;
    i32 sign = 1;
    if (degrees > 180) {
        degrees = 360 - degrees;
        sign = -1;
    }
    i32 product = (i32)degrees * (180 - (i32)degrees);
    return sign * (4 * product * 1000) / (40500 - product);
}

static void draw_app_line(const struct app_window *window, i32 x0, i32 y0,
                          i32 x1, i32 y1, u32 color) {
    i32 dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    i32 sx = x0 < x1 ? 1 : -1;
    i32 dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    i32 sy = y0 < y1 ? 1 : -1;
    i32 error = dx + dy;
    for (;;) {
        if (x0 >= 0 && y0 >= 0) {
            draw_app_pixel(window, (u32)x0, (u32)y0, color);
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        i32 twice_error = 2 * error;
        if (twice_error >= dy) {
            error += dy;
            x0 += sx;
        }
        if (twice_error <= dx) {
            error += dx;
            y0 += sy;
        }
    }
}

static u32 snake_random(struct app_window *window, u32 limit) {
    u64 value = window->random_state;
    value ^= value << 13;
    value ^= value >> 7;
    value ^= value << 17;
    window->random_state = value;
    return limit == 0 ? 0 : (u32)(value % limit);
}

static u32 snake_cell_occupied(const struct app_window *window, u32 x,
                               u32 y) {
    for (u32 segment = 0; segment < window->snake_length; segment++) {
        u32 index =
            (window->snake_head + SNAKE_CAPACITY - segment) % SNAKE_CAPACITY;
        if (window->snake_x[index] == x && window->snake_y[index] == y) {
            return 1;
        }
    }
    return 0;
}

static void snake_place_food(struct app_window *window) {
    u32 cells = window->snake_columns * window->snake_rows;
    u32 start = snake_random(window, cells);
    for (u32 offset = 0; offset < cells; offset++) {
        u32 candidate = (start + offset) % cells;
        u32 x = candidate % window->snake_columns;
        u32 y = candidate / window->snake_columns;
        if (!snake_cell_occupied(window, x, y)) {
            window->snake_food_x = x;
            window->snake_food_y = y;
            return;
        }
    }
    window->snake_game_over = 1;
}

static void reset_snake_window(struct app_window *window) {
    window->snake_head = 2;
    window->snake_length = 3;
    window->snake_direction = SNAKE_RIGHT;
    window->snake_game_over = 0;
    window->snake_x[2] = window->snake_columns / 2;
    window->snake_y[2] = window->snake_rows / 2;
    window->snake_x[1] = window->snake_x[2] - 1;
    window->snake_y[1] = window->snake_y[2];
    window->snake_x[0] = window->snake_x[2] - 2;
    window->snake_y[0] = window->snake_y[2];
    snake_place_food(window);
    window->next_update = uptime_milliseconds() + 120;
}

static void copy_app_window(struct app_window *destination,
                            const struct app_window *source) {
    u8 *destination_bytes = (u8 *)destination;
    const u8 *source_bytes = (const u8 *)source;
    for (u32 index = 0; index < sizeof(*destination); index++) {
        destination_bytes[index] = source_bytes[index];
    }
}

static void initialize_app_window(struct app_window *window, u32 app_id,
                                  u32 x, u32 y, u32 width, u32 height) {
    u8 *bytes = (u8 *)window;
    for (u32 index = 0; index < sizeof(*window); index++) {
        bytes[index] = 0;
    }
    window->app_id = app_id;
    window->x = x;
    window->y = y;
    window->width = width;
    window->height = height;
    window->visible = 1;
    window->random_state = uptime_milliseconds() ^ (u64)(x * 65537 + y + 1);
    if (window->random_state == 0) {
        window->random_state = 1;
    }
    if (app_id == USER_APP_SNAKE) {
        window->snake_columns = (width - 40) / 12;
        window->snake_rows = (height - 100) / 12;
        if (window->snake_columns > 32) window->snake_columns = 32;
        if (window->snake_rows > 16) window->snake_rows = 16;
        window->snake_started = 0;
        reset_snake_window(window);
    } else if (app_id == USER_APP_BROWSER) {
        static const char home[] = "browser://welcome";
        for (u32 i = 0; i < sizeof(home); i++) {
            window->browser_url[i] = home[i];
        }
        window->browser_url_length = sizeof(home) - 1;
        window->browser_page = (char *)mem_alloc(BROWSER_PAGE_CAP);
        window->browser_video_pixels =
            (u32 *)mem_alloc(BROWSER_VIDEO_W * BROWSER_VIDEO_H * sizeof(u32));
        window->browser_history_count = 1;
        window->browser_history_pos = 0;
        for (u32 i = 0; i < sizeof(home); i++) {
            window->browser_history[0][i] = home[i];
        }
        static const char c0[] = "[system] Connected to ttlOS Chatroom";
        for (u32 i = 0; i < sizeof(c0); i++) {
            window->browser_chat_lines[0][i] = c0[i];
        }
        static const char c1[] = "[bot] Type a message below and click Send!";
        for (u32 i = 0; i < sizeof(c1); i++) {
            window->browser_chat_lines[1][i] = c1[i];
        }
        window->browser_chat_count = 2;
        window->browser_video_playing = 1;
        window->next_update = uptime_milliseconds() + 40;
    }
}

static i32 open_app_window(struct app_window windows[APP_WINDOW_MAX],
                           u32 *window_count, u32 app_id,
                           u32 screen_width, u32 screen_height,
                           u32 dock_height) {
    if (!app_is_windowed(app_id)) {
        return -1;
    }
    for (u32 index = 0; index < *window_count; index++) {
        if (windows[index].app_id == app_id) {
            struct app_window selected;
            copy_app_window(&selected, &windows[index]);
            selected.visible = 1;
            for (u32 move = index; move + 1 < *window_count; move++) {
                copy_app_window(&windows[move], &windows[move + 1]);
            }
            copy_app_window(&windows[*window_count - 1], &selected);
            return (i32)(*window_count - 1);
        }
    }
    if (*window_count >= APP_WINDOW_MAX) {
        return -1;
    }

    u32 width = screen_width < APP_WINDOW_WIDTH + 32
                    ? screen_width - 32
                    : APP_WINDOW_WIDTH;
    u32 available_height = screen_height - dock_height - 24;
    u32 height = available_height < APP_WINDOW_HEIGHT
                     ? available_height
                     : APP_WINDOW_HEIGHT;
    if (width < 240 || height < 180) {
        return -1;
    }
    u32 max_x = screen_width - width;
    u32 max_y = screen_height - dock_height - height - 8;
    u32 x = 24 + (*window_count * 32);
    u32 y = 24 + (*window_count * 28);
    if (x > max_x) x = max_x;
    if (y > max_y) y = max_y;
    initialize_app_window(&windows[*window_count], app_id, x, y, width,
                          height);
    (*window_count)++;
    return (i32)(*window_count - 1);
}

static void draw_snake_window(const struct theme_palette *theme,
                              const struct app_window *window) {
    u32 left = window->x + 12;
    u32 top = window->y + APP_WINDOW_TITLE_HEIGHT + 48;
    u32 cell_size = 12;
    u32 board_width = window->snake_columns * cell_size;
    u32 board_height = window->snake_rows * cell_size;
    fill_rect(left, top, board_width, board_height, 0x182830);
    for (u32 x = 0; x <= window->snake_columns; x++) {
        fill_rect(left + x * cell_size, top, 1, board_height, 0x243640);
    }
    for (u32 y = 0; y <= window->snake_rows; y++) {
        fill_rect(left, top + y * cell_size, board_width, 1, 0x243640);
    }
    for (u32 segment = 0; segment < window->snake_length; segment++) {
        u32 index =
            (window->snake_head + SNAKE_CAPACITY - segment) % SNAKE_CAPACITY;
        fill_rect(left + window->snake_x[index] * cell_size + 1,
                  top + window->snake_y[index] * cell_size + 1,
                  cell_size - 1, cell_size - 1,
                  segment == 0 ? 0x7CFC9A : 0x32CD72);
    }
    fill_rect(left + window->snake_food_x * cell_size + 3,
              top + window->snake_food_y * cell_size + 3, cell_size - 4,
              cell_size - 4, 0xFF5C5C);
    if (!window->snake_started) {
        draw_text(window->x + 12, window->y + 40, "Enter starts; arrows/WASD move",
                  29, theme->text, theme->window);
    } else if (window->snake_game_over) {
        draw_text(window->x + 12, window->y + 40,
                  "Game over - press R to restart", 30, theme->close,
                  theme->window);
    } else {
        draw_text(window->x + 12, window->y + 40,
                  "Arrows/WASD move; eat the red food", 35, theme->text,
                  theme->window);
    }
}

static void draw_3d_window(const struct theme_palette *theme,
                           const struct app_window *window) {
    static const i32 vertices[8][3] = {
        {-70, -70, -70}, {70, -70, -70}, {70, 70, -70}, {-70, 70, -70},
        {-70, -70, 70},  {70, -70, 70},  {70, 70, 70},  {-70, 70, 70}};
    static const u8 edges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
        {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    i32 px[8];
    i32 py[8];
    i32 angle = (i32)window->angle;
    i32 sx = app_sine((u32)angle);
    i32 cx = app_sine((u32)(angle + 90));
    i32 sy = app_sine((u32)(angle * 2));
    i32 cy = app_sine((u32)(angle * 2 + 90));
    i32 sz = app_sine((u32)(angle / 2));
    i32 cz = app_sine((u32)(angle / 2 + 90));
    i32 view_width = (i32)window->width - 24;
    i32 view_height = (i32)window->height - 64;
    i32 center_x = view_width / 2;
    i32 center_y = view_height / 2;
    i32 focal = center_x < center_y ? center_x : center_y;
    focal = focal * 3 / 2;

    fill_rect(window->x + 12, window->y + APP_WINDOW_TITLE_HEIGHT + 48,
              (u32)view_width, (u32)view_height, 0x101820);
    draw_text(window->x + 12, window->y + 40,
              "Rotating cube - Space pauses", 28, theme->text, theme->window);
    for (u32 index = 0; index < 8; index++) {
        i32 x = vertices[index][0];
        i32 y = vertices[index][1];
        i32 z = vertices[index][2];
        i32 ry = (y * cx - z * sx) / 1000;
        i32 rz = (y * sx + z * cx) / 1000;
        i32 rx = (x * cy + rz * sy) / 1000;
        rz = (-x * sy + rz * cy) / 1000;
        i32 fx = (rx * cz - ry * sz) / 1000;
        i32 fy = (rx * sz + ry * cz) / 1000;
        i32 depth = rz + 320;
        px[index] = center_x + fx * focal / depth;
        py[index] = center_y - fy * focal / depth;
    }
    for (u32 edge = 0; edge < 12; edge++) {
        draw_app_line(window, px[edges[edge][0]], py[edges[edge][0]],
                      px[edges[edge][1]], py[edges[edge][1]], theme->accent);
    }
}

static void draw_editor_window(const struct theme_palette *theme,
                               const struct app_window *window,
                               u32 focused) {
    u32 left = window->x + 12;
    u32 top = window->y + APP_WINDOW_TITLE_HEIGHT + 48;
    u32 columns = (window->width - 28) / 8;
    u32 rows = (window->height - 72) / 16;
    u32 line = 0;
    u32 column = 0;
    u32 cursor_x = 0;
    u32 cursor_y = 0;
    fill_rect(left, top, window->width - 24, window->height - 64,
              theme->window);
    draw_text(window->x + 12, window->y + 40,
              "Scratch editor - text is not saved", 34, theme->text,
              theme->window);
    for (u32 index = 0; index < window->editor_length; index++) {
        if (line >= rows) break;
        if (column >= columns || window->editor[index] == '\n') {
            line++;
            column = 0;
            if (window->editor[index] == '\n') continue;
        }
        if (index + 1 == window->editor_length) {
            cursor_x = column + 1;
            cursor_y = line;
        }
        draw_text(left + column * 8, top + line * 16,
                  &window->editor[index], 1, theme->text, theme->window);
        column++;
    }
    if (window->editor_length == 0) {
        cursor_x = 0;
        cursor_y = 0;
    }
    if (focused && line < rows && cursor_y < rows && cursor_x < columns) {
        draw_text(left + cursor_x * 8, top + cursor_y * 16, "_", 1,
                  theme->accent, theme->window);
    }
}

static void draw_fastfetch_window(const struct theme_palette *theme,
                                 const struct app_window *window) {
    u32 x = window->x + 16;
    u32 y = window->y + APP_WINDOW_TITLE_HEIGHT + 54;
    draw_text(x, y, "TTL OS", 6, theme->accent, theme->window);
    draw_text(x, y + 32, "OS: Tung Tung Larp OS", 21, theme->text,
              theme->window);
    draw_text(x, y + 56, "Kernel: ttlOS-0.1", 17, theme->text,
              theme->window);
    draw_text(x, y + 80, "Architecture: x86_64", 20, theme->text,
              theme->window);
    draw_text(x, y + 104, "UI: Ring-3 desktop", 18, theme->text,
              theme->window);
}

static u32 str_eq(const char *a, const char *b) {
    u32 i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == '\0' && b[i] == '\0';
}

static u32 str_starts(const char *s, const char *p) {
    u32 i = 0;
    while (p[i]) {
        if (s[i] != p[i]) return 0;
        i++;
    }
    return 1;
}

static void str_copy(char *dst, const char *src, u32 max_len) {
    u32 i = 0;
    while (i + 1 < max_len && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static void browser_push_history(struct app_window *window, const char *url) {
    if (window->browser_history_count > 0 &&
        str_eq(window->browser_history[window->browser_history_pos], url)) {
        return;
    }
    if (window->browser_history_pos + 1 < BROWSER_HISTORY_MAX) {
        if (window->browser_history_count > 0) {
            window->browser_history_pos++;
        }
        str_copy(window->browser_history[window->browser_history_pos], url,
                 BROWSER_URL_MAX);
        window->browser_history_count = window->browser_history_pos + 1;
    } else {
        for (u32 i = 1; i < BROWSER_HISTORY_MAX; i++) {
            str_copy(window->browser_history[i - 1], window->browser_history[i],
                     BROWSER_URL_MAX);
        }
        str_copy(window->browser_history[BROWSER_HISTORY_MAX - 1], url,
                 BROWSER_URL_MAX);
        window->browser_history_pos = BROWSER_HISTORY_MAX - 1;
        window->browser_history_count = BROWSER_HISTORY_MAX;
    }
}

static void browser_render_video_frame(struct app_window *window) {
    if (!window->browser_video_pixels) return;
    if (window->browser_video_relay && net_ready() && window->browser_page) {
        u64 len = 0;
        u32 rw = 80;
        u32 rh = 60;
        u32 frame_bytes = rw * rh * sizeof(u32);
        if (http_get("http://10.0.2.2:18080/frame.raw",
                     window->browser_page, BROWSER_PAGE_CAP, &len) &&
            len >= frame_bytes) {
            const u32 *src = (const u32 *)window->browser_page;
            for (u32 y = 0; y < rh; y++) {
                for (u32 x = 0; x < rw; x++) {
                    u32 px = src[y * rw + x];
                    u32 dy = y * 2;
                    u32 dx = x * 2;
                    window->browser_video_pixels[dy * BROWSER_VIDEO_W + dx] = px;
                    window->browser_video_pixels[dy * BROWSER_VIDEO_W + dx + 1] = px;
                    window->browser_video_pixels[(dy + 1) * BROWSER_VIDEO_W + dx] = px;
                    window->browser_video_pixels[(dy + 1) * BROWSER_VIDEO_W + dx + 1] = px;
                }
            }
            return;
        }
        window->browser_video_relay = 0;
    }
    u32 t = window->browser_video_frame;
    for (u32 y = 0; y < BROWSER_VIDEO_H; y++) {
        for (u32 x = 0; x < BROWSER_VIDEO_W; x++) {
            u32 r = ((x + t * 3) * 2) & 0xFF;
            u32 g = ((y + t * 2) * 2) & 0xFF;
            u32 b = (((x ^ y) + t) * 3) & 0xFF;
            if ((x >= 18 + (t * 2) % 90 && x <= 38 + (t * 2) % 90) &&
                (y >= 40 && y <= 80)) {
                r = 0x7C;
                g = 0xFC;
                b = 0x9A;
            }
            window->browser_video_pixels[y * BROWSER_VIDEO_W + x] =
                (r << 16) | (g << 8) | b;
        }
    }
}

static void browser_load(struct app_window *window, u32 record_history) {
    window->browser_scroll = 0;
    window->browser_status = 0;
    window->browser_page_len = 0;
    if (record_history) {
        browser_push_history(window, window->browser_url);
    }
    if (str_eq(window->browser_url, "browser://welcome") ||
        str_eq(window->browser_url, "browser://video") ||
        str_eq(window->browser_url, "browser://chat") ||
        str_eq(window->browser_url, "browser://speedtest")) {
        if (str_eq(window->browser_url, "browser://video")) {
            window->browser_video_playing = 1;
            browser_render_video_frame(window);
        } else if (str_eq(window->browser_url, "browser://speedtest")) {
            window->browser_speed_kbps = 0;
            window->browser_speed_ms = 0;
            if (net_ready() && window->browser_page) {
                u64 t0 = uptime_milliseconds();
                u64 bytes = 0;
                if (http_get("https://fast.com/", window->browser_page,
                             BROWSER_PAGE_CAP - 1, &bytes) && bytes > 0) {
                    u64 elapsed = uptime_milliseconds() - t0;
                    if (elapsed == 0) elapsed = 1;
                    window->browser_speed_ms = (u32)elapsed;
                    window->browser_speed_kbps = (u32)((bytes * 8) / elapsed);
                }
            }
        }
        window->browser_status = 1;
        return;
    }
    if (!net_ready() || !window->browser_page) {
        window->browser_status = 3;
        return;
    }
    u64 len = 0;
    if (http_get(window->browser_url, window->browser_page,
                 BROWSER_PAGE_CAP - 1, &len)) {
        window->browser_page[len] = '\0';
        window->browser_page_len = (u32)len;
        window->browser_status = 1;
    } else {
        window->browser_status = 4;
    }
}

static u32 hex_digit(char c) {
    if (c >= '0' && c <= '9') return (u32)(c - '0');
    if (c >= 'a' && c <= 'f') return (u32)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (u32)(c - 'A' + 10);
    return 0xFF;
}

static u32 css_parse_color(const char *s, u32 len, u32 *out) {
    while (len > 0 && (*s == ' ' || *s == '\t')) { s++; len--; }
    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == ';')) len--;
    if (len == 0) return 0;
    if (s[0] == '#') {
        if (len == 7) {
            u32 val = 0;
            for (u32 i = 1; i < 7; i++) {
                u32 d = hex_digit(s[i]);
                if (d == 0xFF) return 0;
                val = (val << 4) | d;
            }
            *out = val;
            return 1;
        }
        if (len == 4) {
            u32 r = hex_digit(s[1]), g = hex_digit(s[2]), b = hex_digit(s[3]);
            if (r == 0xFF || g == 0xFF || b == 0xFF) return 0;
            *out = ((r * 17) << 16) | ((g * 17) << 8) | (b * 17);
            return 1;
        }
        return 0;
    }
    struct { const char *name; u32 color; } table[] = {
        {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF4040},
        {"green", 0x40D070}, {"blue", 0x4CA0FF}, {"yellow", 0xFFE040},
        {"cyan", 0x40E0E0}, {"gray", 0x909AA4}, {"grey", 0x909AA4},
        {"orange", 0xFFA040}, {"purple", 0xB070E0},
    };
    for (u32 i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
        u32 j = 0;
        while (j < len && table[i].name[j]) {
            char c = s[j];
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c != table[i].name[j]) break;
            j++;
        }
        if (j == len && table[i].name[j] == '\0') {
            *out = table[i].color;
            return 1;
        }
    }
    return 0;
}

struct css_rule {
    char selector[24];
    u32 has_fg;
    u32 fg;
    u32 has_bg;
    u32 bg;
    u32 hidden;
};

static void css_apply_decls(const char *decls, u32 len, struct css_rule *rule) {
    u32 i = 0;
    while (i < len) {
        while (i < len && (decls[i] == ' ' || decls[i] == '\n' || decls[i] == '\r' || decls[i] == '\t' || decls[i] == ';')) i++;
        u32 ks = i;
        while (i < len && decls[i] != ':' && decls[i] != ';') i++;
        u32 ke = i;
        if (i >= len || decls[i] != ':') { i++; continue; }
        i++;
        while (i < len && (decls[i] == ' ' || decls[i] == '\t')) i++;
        u32 vs = i;
        while (i < len && decls[i] != ';') i++;
        u32 ve = i;
        while (ke > ks && (decls[ke - 1] == ' ' || decls[ke - 1] == '\t')) ke--;
        u32 klen = ke - ks;
        u32 vlen = ve - vs;
        if (klen == 5 && str_starts(decls + ks, "color")) {
            if (css_parse_color(decls + vs, vlen, &rule->fg)) rule->has_fg = 1;
        } else if ((klen == 16 && str_starts(decls + ks, "background-color")) ||
                   (klen == 10 && str_starts(decls + ks, "background"))) {
            if (css_parse_color(decls + vs, vlen, &rule->bg)) rule->has_bg = 1;
        } else if (klen == 7 && str_starts(decls + ks, "display") &&
                   vlen >= 4 && str_starts(decls + vs, "none")) {
            rule->hidden = 1;
        }
    }
}

static void draw_browser_button(const struct theme_palette *theme, u32 x, u32 y,
                                u32 w, u32 h, const char *label, u32 len,
                                u32 bg) {
    fill_rect(x, y, w, h, bg);
    u32 tx = x + (w > len * 8 ? (w - len * 8) / 2 : 2);
    u32 ty = y + (h > 16 ? (h - 16) / 2 : 1);
    draw_text(tx, ty, label, len, theme->text, bg);
}

static void draw_browser_window(const struct theme_palette *theme,
                                struct app_window *window, u32 focused) {
    u32 x = window->x + 8;
    u32 y = window->y + APP_WINDOW_TITLE_HEIGHT + 6;
    u32 w = window->width - 16;
    u32 bar_h = 22;

    draw_browser_button(theme, x, y, 22, bar_h, "<", 1, theme->icon);
    draw_browser_button(theme, x + 26, y, 22, bar_h, ">", 1, theme->icon);
    draw_browser_button(theme, x + 52, y, 22, bar_h, "R", 1, theme->icon);
    draw_browser_button(theme, x + 78, y, 22, bar_h, "H", 1, theme->icon);

    u32 url_x = x + 106;
    u32 right_btns = 86;
    u32 url_w = w > 106 + right_btns ? w - 106 - right_btns : 80;
    fill_rect(url_x, y, url_w, bar_h, theme->dock);
    u32 max_chars = url_w > 12 ? (url_w - 12) / 8 : 1;
    u32 show_len = window->browser_url_length < max_chars
                       ? window->browser_url_length
                       : max_chars;
    draw_text(url_x + 4, y + 3, window->browser_url, show_len, theme->accent,
              theme->dock);
    if (focused && window->browser_focus == 0 && show_len < max_chars) {
        draw_text(url_x + 4 + show_len * 8, y + 3, "_", 1, theme->text,
                  theme->dock);
    }

    draw_browser_button(theme, url_x + url_w + 4, y, 22, bar_h, "X", 1,
                        theme->close);
    draw_browser_button(theme, url_x + url_w + 30, y, 28, bar_h, "Go", 2,
                        theme->icon);
    draw_browser_button(theme, url_x + url_w + 62, y, 20, bar_h, "^", 1,
                        theme->icon);

    u32 content_y = y + bar_h + 8;
    u32 content_h =
        window->y + window->height - content_y - 24;
    fill_rect(x, content_y, w, content_h, theme->window);
    window->browser_link_count = 0;

    if (str_eq(window->browser_url, "browser://welcome")) {
        draw_text(x + 4, content_y + 4, "ttlOS Ring-3 Web Browser", 24,
                  theme->accent, theme->window);
        draw_text(x + 4, content_y + 24,
                  "Click a link below or enter an http:// URL above:", 50,
                  theme->text, theme->window);

        static const char *l1 = "browser://video";
        static const char *l2 = "browser://chat";
        static const char *l3 = "browser://speedtest";
        static const char *l4 = "https://fast.com";
        const char *links[4] = {l1, l2, l3, l4};
        const char *labels[4] = {
            "[1] Video Player / YouTube Relay (browser://video)",
            "[2] Live Chatroom (browser://chat)",
            "[3] Network Speed Test (browser://speedtest)",
            "[4] Fast.com (https://fast.com)",
        };
        for (u32 i = 0; i < 4; i++) {
            u32 ly = content_y + 52 + i * 24;
            u32 len = 0;
            while (labels[i][len]) len++;
            draw_text(x + 8, ly, labels[i], len, theme->accent, theme->dock);
            if (window->browser_link_count < BROWSER_LINK_MAX) {
                u32 idx = window->browser_link_count++;
                str_copy(window->browser_link_urls[idx], links[i],
                         BROWSER_URL_MAX);
                window->browser_link_x[idx] = x + 8;
                window->browser_link_y[idx] = ly;
                window->browser_link_w[idx] = len * 8;
                window->browser_link_h[idx] = 18;
            }
        }
    } else if (str_eq(window->browser_url, "browser://video")) {
        draw_text(x + 4, content_y + 4, "ttlOS Video Player (Stream / Relay)", 35,
                  theme->accent, theme->window);
        u32 vx = x + 8;
        u32 vy = content_y + 28;
        if (window->browser_video_pixels) {
            blit_rect(window->browser_video_pixels, vx, vy, BROWSER_VIDEO_W,
                      BROWSER_VIDEO_H);
        }
        draw_browser_button(theme, vx, vy + BROWSER_VIDEO_H + 8, 74, 22,
                            window->browser_video_playing ? "Pause" : "Play",
                            window->browser_video_playing ? 5 : 4, theme->icon);
        draw_browser_button(theme, vx + 82, vy + BROWSER_VIDEO_H + 8, 78, 22,
                            window->browser_video_relay ? "Local" : "Relay",
                            5, theme->icon);
        draw_text(vx + 168, vy + BROWSER_VIDEO_H + 11,
                  window->browser_video_relay ? "HTTP Relay (10.0.2.2:18080)"
                                              : "160x120 local stream",
                  window->browser_video_relay ? 27 : 20, theme->text,
                  theme->window);
    } else if (str_eq(window->browser_url, "browser://speedtest")) {
        draw_text(x + 4, content_y + 4, "ttlOS Network Speed Test", 24,
                  theme->accent, theme->window);
        if (window->browser_speed_kbps > 0) {
            char msg[64];
            u32 mbps = window->browser_speed_kbps / 1000;
            u32 frac = (window->browser_speed_kbps % 1000) / 100;
            u32 p = 0;
            const char *pfx = "Speed: ";
            while (pfx[p]) { msg[p] = pfx[p]; p++; }
            if (mbps >= 10) msg[p++] = (char)('0' + (mbps / 10) % 10);
            msg[p++] = (char)('0' + mbps % 10);
            msg[p++] = '.';
            msg[p++] = (char)('0' + frac);
            const char *sfx = " Mbps";
            for (u32 si = 0; sfx[si]; si++) msg[p++] = sfx[si];
            msg[p] = '\0';
            draw_text(x + 4, content_y + 32, msg, p, theme->accent,
                      theme->window);
        } else {
            draw_text(x + 4, content_y + 32,
                      "Speed test failed or offline.", 29, theme->text,
                      theme->window);
        }
        draw_browser_button(theme, x + 4, content_y + 64, 96, 22, "Retest", 6,
                            theme->icon);
    } else if (str_eq(window->browser_url, "browser://chat")) {
        draw_text(x + 4, content_y + 4, "ttlOS Chatroom", 14, theme->accent,
                  theme->window);
        u32 rows = content_h > 64 ? (content_h - 64) / 18 : 2;
        if (rows > BROWSER_CHAT_CAP) rows = BROWSER_CHAT_CAP;
        u32 start = window->browser_chat_count > rows
                        ? window->browser_chat_count - rows
                        : 0;
        for (u32 i = start; i < window->browser_chat_count; i++) {
            u32 len = 0;
            while (window->browser_chat_lines[i][len]) len++;
            u32 maxc = w > 16 ? (w - 16) / 8 : 1;
            if (len > maxc) len = maxc;
            draw_text(x + 8, content_y + 26 + (i - start) * 18,
                      window->browser_chat_lines[i], len, theme->text,
                      theme->window);
        }
        u32 iy = content_y + content_h - 28;
        u32 iw = w > 130 ? w - 130 : 80;
        fill_rect(x + 4, iy, iw, 22, theme->dock);
        u32 ilen = window->browser_chat_input_len;
        u32 maxic = iw > 12 ? (iw - 12) / 8 : 1;
        if (ilen > maxic) ilen = maxic;
        draw_text(x + 8, iy + 3, window->browser_chat_input, ilen, theme->text,
                  theme->dock);
        if (focused && window->browser_focus == 1 && ilen < maxic) {
            draw_text(x + 8 + ilen * 8, iy + 3, "_", 1, theme->accent,
                      theme->dock);
        }
        draw_browser_button(theme, x + 8 + iw, iy, 54, 22, "Send", 4,
                            theme->icon);
        draw_browser_button(theme, x + 66 + iw, iy, 58, 22, "Sync", 4,
                            theme->icon);
    } else if (window->browser_status == 2) {
        draw_text(x + 4, content_y + 8,
                  "HTTPS (TLS) is not supported yet; try http://...", 48,
                  theme->text, theme->window);
    } else if (window->browser_status == 3) {
        draw_text(x + 4, content_y + 8, "Network interface not ready.", 28,
                  theme->text, theme->window);
    } else if (window->browser_status == 4) {
        draw_text(x + 4, content_y + 8, "HTTP request failed or timed out.", 33,
                  theme->text, theme->window);
    } else if (window->browser_page && window->browser_page_len > 0) {
        struct css_rule rules[24];
        u32 rule_count = 0;
        const char *scan = window->browser_page;
        while (*scan && rule_count < 24) {
            if (str_starts(scan, "<style")) {
                while (*scan && *scan != '>') scan++;
                if (*scan) scan++;
                while (*scan && !str_starts(scan, "</style")) {
                    while (*scan && (*scan == ' ' || *scan == '\n' || *scan == '\r' || *scan == '\t')) scan++;
                    const char *sel = scan;
                    while (*scan && *scan != '{' && !str_starts(scan, "</style")) scan++;
                    if (*scan != '{') break;
                    u32 sel_len = (u32)(scan - sel);
                    while (sel_len > 0 && (sel[sel_len - 1] == ' ' || sel[sel_len - 1] == '\t')) sel_len--;
                    scan++;
                    const char *body = scan;
                    while (*scan && *scan != '}' && !str_starts(scan, "</style")) scan++;
                    u32 body_len = (u32)(scan - body);
                    if (*scan == '}') scan++;
                    if (sel_len > 0 && sel_len < 24 && rule_count < 24) {
                        struct css_rule *r = &rules[rule_count++];
                        r->has_fg = 0; r->has_bg = 0; r->hidden = 0;
                        for (u32 si = 0; si < sel_len; si++) r->selector[si] = sel[si];
                        r->selector[sel_len] = '\0';
                        css_apply_decls(body, body_len, r);
                    }
                }
            }
            if (*scan) scan++;
        }

        u32 page_bg = theme->window;
        u32 page_fg = theme->text;
        for (u32 ri = 0; ri < rule_count; ri++) {
            if (str_eq(rules[ri].selector, "body")) {
                if (rules[ri].has_bg) page_bg = rules[ri].bg;
                if (rules[ri].has_fg) page_fg = rules[ri].fg;
            }
        }
        fill_rect(x, content_y, w, content_h, page_bg);

        u32 cols = w > 16 ? (w - 16) / 8 : 10;
        u32 max_rows = content_h / 16;
        const char *html = window->browser_page;
        u32 cx = 0;
        u32 cy = 0;
        u32 skip = 0;
        u32 in_link = 0;
        u32 cur_fg = page_fg;
        u32 cur_bg = page_bg;
        u32 css_hidden = 0;
        char link_href[BROWSER_URL_MAX];
        link_href[0] = '\0';
        u32 link_start_x = 0;
        u32 link_start_y = 0;
        while (*html && cy < window->browser_scroll + max_rows) {
            if (str_starts(html, "<!--")) {
                html += 4;
                while (*html && !str_starts(html, "-->")) html++;
                if (str_starts(html, "-->")) html += 3;
                continue;
            }
            if (*html == '<') {
                html++;
                u32 closing = *html == '/';
                if (closing) html++;
                char tag_name[16];
                u32 tn = 0;
                while (html[tn] && html[tn] != ' ' && html[tn] != '>' && html[tn] != '/' && tn < 15) {
                    char tc = html[tn];
                    if (tc >= 'A' && tc <= 'Z') tc += 'a' - 'A';
                    tag_name[tn++] = tc;
                }
                tag_name[tn] = '\0';
                char tag = tag_name[0];
                if (!closing) {
                    cur_fg = page_fg;
                    cur_bg = page_bg;
                    css_hidden = 0;
                    if (tag == 'h') cur_fg = theme->accent;
                    for (u32 ri = 0; ri < rule_count; ri++) {
                        if (str_eq(rules[ri].selector, tag_name)) {
                            if (rules[ri].has_fg) cur_fg = rules[ri].fg;
                            if (rules[ri].has_bg) cur_bg = rules[ri].bg;
                            if (rules[ri].hidden) css_hidden = 1;
                        }
                    }
                    const char *sp = html;
                    while (*sp && *sp != '>') {
                        if (str_starts(sp, "style=\"")) {
                            sp += 7;
                            const char *sv = sp;
                            while (*sp && *sp != '"') sp++;
                            struct css_rule inline_r = {{0}, 0, 0, 0, 0, 0};
                            css_apply_decls(sv, (u32)(sp - sv), &inline_r);
                            if (inline_r.has_fg) cur_fg = inline_r.fg;
                            if (inline_r.has_bg) cur_bg = inline_r.bg;
                            if (inline_r.hidden) css_hidden = 1;
                            break;
                        }
                        sp++;
                    }
                } else {
                    cur_fg = page_fg;
                    cur_bg = page_bg;
                    css_hidden = 0;
                }
                if (!closing && tag == 'a') {
                    const char *p = html;
                    while (*p && *p != '>') {
                        if (str_starts(p, "href=\"")) {
                            p += 6;
                            u32 hi = 0;
                            while (*p && *p != '"' && hi + 1 < BROWSER_URL_MAX) {
                                link_href[hi++] = *p++;
                            }
                            link_href[hi] = '\0';
                            in_link = 1;
                            link_start_x = cx;
                            link_start_y = cy;
                            break;
                        }
                        p++;
                    }
                } else if (closing && tag == 'a' && in_link) {
                    if (cy >= window->browser_scroll &&
                        cy == link_start_y && cx > link_start_x &&
                        window->browser_link_count < BROWSER_LINK_MAX) {
                        u32 idx = window->browser_link_count++;
                        str_copy(window->browser_link_urls[idx], link_href,
                                 BROWSER_URL_MAX);
                        window->browser_link_x[idx] = x + 4 + link_start_x * 8;
                        window->browser_link_y[idx] =
                            content_y + (cy - window->browser_scroll) * 16;
                        window->browser_link_w[idx] = (cx - link_start_x) * 8;
                        window->browser_link_h[idx] = 16;
                    }
                    in_link = 0;
                }
                if (!closing && (str_starts(html, "script") ||
                                 str_starts(html, "style"))) {
                    skip = 1;
                } else if (closing && (str_starts(html, "script") ||
                                       str_starts(html, "style"))) {
                    skip = 0;
                }
                while (*html && *html != '>') html++;
                if (*html) html++;
                if (!skip && (tag == 'h' || tag == 'p' || tag == 'd' ||
                              tag == 'l' || tag == 'b' || tag == 't')) {
                    if (cx != 0 || closing) {
                        cx = 0;
                        cy++;
                    }
                }
                continue;
            }
            if (skip || css_hidden) {
                html++;
                continue;
            }
            char c = *html++;
            if (c == '\r') continue;
            if (c == ' ' || c == '\n' || c == '\t') {
                if (cx > 0 && cx < cols) cx++;
                continue;
            }
            if (cx >= cols) {
                cx = 0;
                cy++;
            }
            if (cy >= window->browser_scroll &&
                cy < window->browser_scroll + max_rows) {
                char buf[2] = {c, '\0'};
                draw_text(x + 4 + cx * 8,
                          content_y + (cy - window->browser_scroll) * 16, buf,
                          1, in_link ? theme->accent : cur_fg,
                          cur_bg);
            }
            cx++;
        }
    }

    u32 sy = window->y + window->height - 20;
    draw_text(x + 4, sy,
              net_ready() ? "Net: Ready" : "Net: Offline",
              net_ready() ? 10 : 12, theme->accent, theme->window);
    draw_browser_button(theme, x + w - 22, sy - 2, 20, 18, "v", 1, theme->icon);
}

static void draw_app_window(const struct theme_palette *theme,
                            struct app_window *window,
                            u32 focused) {
    u32 title_length;
    const char *title = app_window_title(window->app_id, &title_length);
    fill_rect(window->x - 2, window->y - 2, window->width + 4,
              window->height + 4, theme->border);
    fill_rect(window->x, window->y, window->width, window->height,
              theme->window);
    fill_rect(window->x, window->y, window->width, APP_WINDOW_TITLE_HEIGHT,
              theme->title);
    draw_app_icon(theme, window->app_id, window->x + 6, window->y + 5, 22,
                  theme->icon);
    draw_text(window->x + 34, window->y + 8, title, title_length, theme->text,
              theme->title);
    u32 button_y = window->y + 6;
    u32 minimize_x = window->x + window->width - 82;
    u32 maximize_x = window->x + window->width - 56;
    u32 close_x = window->x + window->width - 30;
    fill_rect(minimize_x, button_y, 22, 20, theme->icon);
    fill_rect(maximize_x, button_y, 22, 20, theme->icon);
    fill_rect(close_x, button_y, 22, 20, theme->close);
    fill_rect(minimize_x + 6, button_y + 14, 10, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 4, 12, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 14, 12, 2, theme->text);
    fill_rect(maximize_x + 5, button_y + 4, 2, 12, theme->text);
    fill_rect(maximize_x + 15, button_y + 4, 2, 12, theme->text);
    for (u32 offset = 0; offset < 8; offset++) {
        fill_rect(close_x + 7 + offset, button_y + 5 + offset, 2, 2,
                  theme->text);
        fill_rect(close_x + 7 + offset, button_y + 12 - offset, 2, 2,
                  theme->text);
    }

    if (window->app_id == USER_APP_SNAKE) {
        draw_snake_window(theme, window);
    } else if (window->app_id == USER_APP_3D) {
        draw_3d_window(theme, window);
    } else if (window->app_id == USER_APP_EDITOR) {
        draw_editor_window(theme, window, focused);
    } else if (window->app_id == USER_APP_FASTFETCH) {
        draw_fastfetch_window(theme, window);
    } else if (window->app_id == USER_APP_BROWSER) {
        draw_browser_window(theme, window, focused);
    }
}

static u32 update_app_windows(struct app_window windows[APP_WINDOW_MAX],
                              u32 window_count, i32 focused_window,
                              u32 scancode, char character, u32 key_pressed,
                              u32 key_extended) {
    u32 redraw = 0;
    u64 now = uptime_milliseconds();
    for (u32 index = 0; index < window_count; index++) {
        struct app_window *window = &windows[index];
        if (!window->visible) continue;
        if (window->app_id == USER_APP_3D) {
            if ((i32)index == focused_window && key_pressed &&
                character == ' ') {
                window->paused = !window->paused;
                redraw = 1;
            }
            if (!window->paused && now >= window->next_update) {
                window->angle = (window->angle + 3) % 360;
                window->next_update = now + 40;
                redraw = 1;
            }
        } else if (window->app_id == USER_APP_SNAKE) {
            if ((i32)index == focused_window && key_pressed) {
                u32 requested = window->snake_direction;
                if (window->snake_started && key_extended) {
                    if (scancode == 0x48) requested = SNAKE_UP;
                    if (scancode == 0x4D) requested = SNAKE_RIGHT;
                    if (scancode == 0x50) requested = SNAKE_DOWN;
                    if (scancode == 0x4B) requested = SNAKE_LEFT;
                } else if (window->snake_started) {
                    if (character == 'w' || character == 'W') requested = SNAKE_UP;
                    if (character == 'd' || character == 'D') requested = SNAKE_RIGHT;
                    if (character == 's' || character == 'S') requested = SNAKE_DOWN;
                    if (character == 'a' || character == 'A') requested = SNAKE_LEFT;
                }
                if (requested != (window->snake_direction + 2) % 4) {
                    window->snake_direction = requested;
                }
                if ((character == '\n' || character == '\r') &&
                    !window->snake_started) {
                    window->snake_started = 1;
                    window->next_update = now + 120;
                    redraw = 1;
                } else if ((character == 'r' || character == 'R') &&
                           window->snake_game_over) {
                    reset_snake_window(window);
                    redraw = 1;
                }
            }
            if (window->snake_started && !window->snake_game_over &&
                now >= window->next_update) {
                window->next_update = now + 120;
                u32 head = window->snake_head;
                u32 x = window->snake_x[head];
                u32 y = window->snake_y[head];
                if (window->snake_direction == SNAKE_UP) {
                    if (y == 0) window->snake_game_over = 1;
                    else y--;
                } else if (window->snake_direction == SNAKE_RIGHT) {
                    if (++x >= window->snake_columns) window->snake_game_over = 1;
                } else if (window->snake_direction == SNAKE_DOWN) {
                    if (++y >= window->snake_rows) window->snake_game_over = 1;
                } else {
                    if (x == 0) window->snake_game_over = 1;
                    else x--;
                }
                if (!window->snake_game_over) {
                    u32 eating = x == window->snake_food_x &&
                                 y == window->snake_food_y;
                    u32 limit = window->snake_length - (eating ? 0 : 1);
                    for (u32 segment = 0; segment < limit; segment++) {
                        u32 position = (head + SNAKE_CAPACITY - segment) %
                                       SNAKE_CAPACITY;
                        if (window->snake_x[position] == x &&
                            window->snake_y[position] == y) {
                            window->snake_game_over = 1;
                            break;
                        }
                    }
                    if (!window->snake_game_over) {
                        window->snake_head = (head + 1) % SNAKE_CAPACITY;
                        window->snake_x[window->snake_head] = x;
                        window->snake_y[window->snake_head] = y;
                        if (eating && window->snake_length < SNAKE_CAPACITY) {
                            window->snake_length++;
                            snake_place_food(window);
                        }
                    }
                }
                redraw = 1;
            }
        } else if (window->app_id == USER_APP_EDITOR &&
                   (i32)index == focused_window && key_pressed &&
                   window->editor_length + 1 < EDITOR_CAPACITY) {
            if (character == '\b' && window->editor_length != 0) {
                window->editor[--window->editor_length] = '\0';
                redraw = 1;
            } else if ((character == '\n' || character == '\r') &&
                       window->editor_length != 0) {
                window->editor[window->editor_length++] = '\n';
                window->editor[window->editor_length] = '\0';
                redraw = 1;
            } else if (character >= 32 && character <= 126) {
                window->editor[window->editor_length++] = character;
                window->editor[window->editor_length] = '\0';
                redraw = 1;
            }
        } else if (window->app_id == USER_APP_BROWSER) {
            if (str_eq(window->browser_url, "browser://video") &&
                window->browser_video_playing && now >= window->next_update) {
                window->browser_video_frame++;
                browser_render_video_frame(window);
                window->next_update = now + 45;
                redraw = 1;
            }
            if ((i32)index == focused_window && key_pressed) {
                if (window->browser_focus == 1 &&
                    str_eq(window->browser_url, "browser://chat")) {
                    if (character == '\b' && window->browser_chat_input_len != 0) {
                        window->browser_chat_input[--window->browser_chat_input_len] = '\0';
                        redraw = 1;
                    } else if ((character == '\n' || character == '\r') &&
                               window->browser_chat_input_len != 0) {
                        if (window->browser_chat_count < BROWSER_CHAT_CAP) {
                            u32 idx = window->browser_chat_count++;
                            str_copy(window->browser_chat_lines[idx], "you: ",
                                     BROWSER_CHAT_LEN);
                            u32 p = 5;
                            for (u32 i = 0; i < window->browser_chat_input_len &&
                                            p + 1 < BROWSER_CHAT_LEN; i++) {
                                window->browser_chat_lines[idx][p++] =
                                    window->browser_chat_input[i];
                            }
                            window->browser_chat_lines[idx][p] = '\0';
                        } else {
                            for (u32 i = 1; i < BROWSER_CHAT_CAP; i++) {
                                str_copy(window->browser_chat_lines[i - 1],
                                         window->browser_chat_lines[i],
                                         BROWSER_CHAT_LEN);
                            }
                            str_copy(window->browser_chat_lines[BROWSER_CHAT_CAP - 1],
                                     "you: ", BROWSER_CHAT_LEN);
                            u32 p = 5;
                            for (u32 i = 0; i < window->browser_chat_input_len &&
                                            p + 1 < BROWSER_CHAT_LEN; i++) {
                                window->browser_chat_lines[BROWSER_CHAT_CAP - 1][p++] =
                                    window->browser_chat_input[i];
                            }
                            window->browser_chat_lines[BROWSER_CHAT_CAP - 1][p] = '\0';
                        }
                        window->browser_chat_input_len = 0;
                        window->browser_chat_input[0] = '\0';
                        redraw = 1;
                    } else if (character >= 32 && character <= 126 &&
                               window->browser_chat_input_len + 1 < BROWSER_CHAT_LEN) {
                        window->browser_chat_input[window->browser_chat_input_len++] =
                            character;
                        window->browser_chat_input[window->browser_chat_input_len] = '\0';
                        redraw = 1;
                    }
                } else {
                    if (character == '\b' && window->browser_url_length != 0) {
                        window->browser_url[--window->browser_url_length] = '\0';
                        redraw = 1;
                    } else if (character == '\n' || character == '\r') {
                        browser_load(window, 1);
                        redraw = 1;
                    } else if (character >= 32 && character <= 126 &&
                               window->browser_url_length + 1 < BROWSER_URL_MAX) {
                        window->browser_url[window->browser_url_length++] = character;
                        window->browser_url[window->browser_url_length] = '\0';
                        redraw = 1;
                    } else if (key_extended && scancode == 0x48 &&
                               window->browser_scroll > 0) {
                        window->browser_scroll--;
                        redraw = 1;
                    } else if (key_extended && scancode == 0x50) {
                        window->browser_scroll++;
                        redraw = 1;
                    }
                }
            }
        }
    }
    return redraw;
}

static i32 focus_app_window(struct app_window windows[APP_WINDOW_MAX],
                            u32 window_count, u32 index) {
    if (index >= window_count) return -1;
    struct app_window selected;
    copy_app_window(&selected, &windows[index]);
    selected.visible = 1;
    for (u32 move = index; move + 1 < window_count; move++) {
        copy_app_window(&windows[move], &windows[move + 1]);
    }
    copy_app_window(&windows[window_count - 1], &selected);
    return (i32)(window_count - 1);
}

static void close_app_window(struct app_window windows[APP_WINDOW_MAX],
                             u32 *window_count, u32 index) {
    if (index >= *window_count) return;
    for (u32 move = index; move + 1 < *window_count; move++) {
        copy_app_window(&windows[move], &windows[move + 1]);
    }
    (*window_count)--;
}

static i32 top_visible_window(const struct app_window *windows,
                              u32 window_count, u32 terminal_visible) {
    for (u32 index = window_count; index != 0; index--) {
        if (windows[index - 1].visible) return (i32)(index - 1);
    }
    return terminal_visible ? -1 : -2;
}

static void dock_metrics(u32 screen_width, u32 window_count,
                         u32 *dock_x, u32 *dock_width) {
    u32 width = (window_count + 2) * 48 + 16;
    u32 max_width = screen_width - 16;
    if (width > max_width) width = max_width;
    *dock_width = width;
    *dock_x = (screen_width - width) / 2;
}

static void draw_desktop(u32 screen_width, u32 screen_height, u32 dock_height,
                         u32 title_height, u32 window_x, u32 window_y,
                         const struct theme_palette *theme,
                         u32 window_width, u32 window_height, u32 window_open,
                         u32 window_visible, struct app_window *app_windows,
                         u32 app_window_count, i32 focused_window,
                         u32 drawer_open,
                         u32 theme_picker_open,
                         const char *query, u32 query_length, u32 selected,
                         char log[LOG_ROWS][MAX_COLUMNS], u32 line_count,
                         const char *input, u32 input_length) {
    fill_rect(0, 0, screen_width, screen_height, theme->desktop);

    u32 dock_y = screen_height - dock_height;
    u32 dock_width;
    u32 dock_x;
    dock_metrics(screen_width, app_window_count, &dock_x, &dock_width);
    fill_rect(dock_x, dock_y, dock_width, dock_height - 8, theme->dock);

    u32 icon_y = dock_y + 4;
    u32 terminal_x = dock_x + 8;
    draw_app_icon(theme, USER_APP_TERMINAL, terminal_x, icon_y, 36,
                  theme->icon);
    if (window_open && window_visible) {
        fill_rect(terminal_x + 17, dock_y + 43, 4, 4, theme->accent);
    }
    for (u32 index = 0; index < app_window_count; index++) {
        u32 icon_x = dock_x + 8 + (index + 1) * 48;
        draw_app_icon(theme, app_windows[index].app_id, icon_x, icon_y, 36,
                      theme->icon);
        fill_rect(icon_x + 16, dock_y + 43, 4, 4,
                  app_windows[index].visible ? theme->accent : theme->border);
    }
    u32 drawer_x = dock_x + 8 + (app_window_count + 1) * 48;
    fill_rect(drawer_x, icon_y, 36, 36, theme->title);
    for (u32 row = 0; row < 2; row++) {
        for (u32 column = 0; column < 2; column++) {
            fill_rect(drawer_x + 8 + column * 11, icon_y + 8 + row * 11, 7, 7,
                      theme->text);
        }
    }

    if (focused_window >= 0) {
        if (window_open && window_visible) {
            draw_terminal_window(theme, title_height, window_x, window_y,
                                 window_width, window_height, log, line_count,
                                 input, input_length);
        }
        for (u32 index = 0; index < app_window_count; index++) {
            if (app_windows[index].visible) {
                draw_app_window(theme, &app_windows[index],
                                (i32)index == focused_window);
            }
        }
    } else {
        for (u32 index = 0; index < app_window_count; index++) {
            if (app_windows[index].visible) {
                draw_app_window(theme, &app_windows[index], 0);
            }
        }
        if (window_open && window_visible) {
            draw_terminal_window(theme, title_height, window_x, window_y,
                                 window_width, window_height, log, line_count,
                                 input, input_length);
        }
    }

    if (drawer_open) {
        draw_app_drawer(theme, screen_width, screen_height, dock_height,
                        query, query_length, selected);
    }

    if (theme_picker_open) {
        u32 panel_x = (screen_width - 360) / 2;
        u32 panel_y = (screen_height - 220) / 2;
        if (panel_x < 4) panel_x = 4;
        if (panel_y < 16) panel_y = 16;
        fill_rect(panel_x - 2, panel_y - 2, 364, 224, theme->border);
        fill_rect(panel_x, panel_y, 360, 220, theme->window);
        draw_text(panel_x + 16, panel_y + 16, "Choose a theme", 14,
                  theme->text, theme->window);
        fill_rect(panel_x + 16, panel_y + 56, 328, 32, theme->title);
        draw_text(panel_x + 24, panel_y + 64, "1  Dark", 7, theme->text,
                  theme->title);
        fill_rect(panel_x + 16, panel_y + 100, 328, 32, theme->title);
        draw_text(panel_x + 24, panel_y + 108, "2  Light", 8, theme->text,
                  theme->title);
        fill_rect(panel_x + 16, panel_y + 144, 328, 32, theme->title);
        draw_text(panel_x + 24, panel_y + 152, "3  Stupid theme", 15,
                  theme->text, theme->title);
        draw_text(panel_x + 16, panel_y + 190, "Esc closes this panel", 21,
                  theme->text, theme->window);
    }
}

__attribute__((noreturn, section(".text.start")))
void user_gui_main(void) {
    u32 screen_width = 0;
    u32 screen_height = 0;
    register u64 screen_rax __asm__("rax") = USER_SYSCALL_SCREEN;
    register u64 screen_rdx __asm__("rdx") = 0;
    __asm__ volatile("int $0x80"
                     : "+a"(screen_rax), "+d"(screen_rdx)
                     :
                     : "rcx", "r11", "memory", "cc");
    screen_width = (u32)screen_rax;
    screen_height = (u32)screen_rdx;

    if (screen_width < 360 || screen_height < 260) {
        static const char message[] = "Screen is too small to open the GUI.\n";
        (void)syscall6(USER_SYSCALL_WRITE, (u64)message,
                       sizeof(message) - 1, 0, 0, 0, 0);
        syscall_exit();
    }

    u32 dock_height = screen_height < 480 ? 48 : 64;
    u32 title_height = 32;
    u32 window_width = screen_width < 1160 ? screen_width - 48 : 1112;
    u32 window_height =
        screen_height < 800 ? screen_height - dock_height - 64 : 720;
    if (window_width < 200 || window_height < 128) {
        static const char message[] = "Screen is too small to open the GUI.\n";
        (void)syscall6(USER_SYSCALL_WRITE, (u64)message,
                       sizeof(message) - 1, 0, 0, 0, 0);
        syscall_exit();
    }

    u32 window_x = (screen_width - window_width) / 2;
    u32 window_y =
        (screen_height - dock_height - window_height) / 2;
    char log[LOG_ROWS][MAX_COLUMNS];
    char input[MAX_INPUT];
    char response[1024];
    u32 line_count;
    u32 log_column;
    u32 input_length = 0;
    clear_log(log, &line_count, &log_column);
    for (u32 index = 0; index < MAX_INPUT; index++) {
        input[index] = '\0';
    }
    static const char greeting[] =
        "GUI runs in ring 3. Type help for commands.\n"
        "Press Tab or click Apps to find an app.\n";
    append_text(log, &line_count, &log_column, greeting,
                sizeof(greeting) - 1);

    u32 window_open = 1;
    u32 window_visible = 1;
    u32 window_maximized = 0;
    u32 saved_term_x = window_x;
    u32 saved_term_y = window_y;
    u32 saved_term_w = window_width;
    u32 saved_term_h = window_height;
    u32 drawer_open = 0;
    u32 theme_picker_open = 0;
    struct app_window app_windows[APP_WINDOW_MAX];
    u32 app_window_count = 0;
    i32 focused_window = -1;
    i32 drag_target = -2;
    u32 theme_mode = saved_theme_mode;
    u32 theme_seed = saved_theme_seed;
    struct theme_palette theme;
    select_theme(&theme, theme_mode, theme_seed);
    char query[APP_SEARCH_MAX];
    u32 query_length = 0;
    u32 selected_app = 0;
    for (u32 index = 0; index < APP_SEARCH_MAX; index++) {
        query[index] = '\0';
    }
    i32 mouse_x = (i32)(screen_width / 2);
    i32 mouse_y = (i32)(screen_height / 2);
    u32 left_button_down = 0;
    u32 dragging = 0;
    i32 drag_offset_x = 0;
    i32 drag_offset_y = 0;
    draw_desktop(screen_width, screen_height, dock_height, title_height,
                 window_x, window_y, &theme, window_width, window_height,
                 window_open, window_visible, app_windows, app_window_count,
                 focused_window, drawer_open, theme_picker_open, query,
                 query_length, selected_app, log, line_count, input,
                 input_length);
    show_cursor(mouse_x, mouse_y);
    present_frame();

    for (;;) {
        u32 redraw = 0;
        u32 cursor_moved = 0;
        u32 window_moved = 0;
        u32 drag_finished = 0;
        u32 previous_window_x = window_x;
        u32 previous_window_y = window_y;
        u64 mouse = syscall6(USER_SYSCALL_MOUSE_EVENT, 0, 0, 0, 0, 0, 0);
        if (mouse & USER_EVENT_AVAILABLE) {
            i8 dx = (i8)(mouse & 0xFF);
            i8 dy = (i8)((mouse >> 8) & 0xFF);
            cursor_moved = dx != 0 || dy != 0;
            mouse_x += dx;
            mouse_y -= dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if ((u32)mouse_x >= screen_width) {
                mouse_x = (i32)screen_width - 1;
            }
            if ((u32)mouse_y >= screen_height) {
                mouse_y = (i32)screen_height - 1;
            }

            u32 button_down = (mouse >> 16) & 1;
            u32 clicked = button_down && !left_button_down;
            u32 dock_y = screen_height - dock_height;
            if (clicked && theme_picker_open) {
                u32 panel_x = (screen_width - 360) / 2;
                u32 panel_y = (screen_height - 220) / 2;
                if (panel_x < 4) panel_x = 4;
                if (panel_y < 16) panel_y = 16;
                if (mouse_x >= (i32)(panel_x + 16) &&
                    mouse_x < (i32)(panel_x + 344)) {
                    if (mouse_y >= (i32)(panel_y + 56) &&
                        mouse_y < (i32)(panel_y + 88)) {
                        theme_mode = 0;
                        select_theme(&theme, theme_mode, theme_seed);
                    } else if (mouse_y >= (i32)(panel_y + 100) &&
                               mouse_y < (i32)(panel_y + 132)) {
                        theme_mode = 1;
                        select_theme(&theme, theme_mode, theme_seed);
                    } else if (mouse_y >= (i32)(panel_y + 144) &&
                               mouse_y < (i32)(panel_y + 176)) {
                        theme_mode = 2;
                        theme_seed = theme_seed * 1664525 + 1013904223 +
                                     (u32)uptime_milliseconds();
                        select_theme(&theme, theme_mode, theme_seed);
                    }
                }
                theme_picker_open = 0;
                redraw = 1;
                dragging = 0;
            } else if (clicked && drawer_open) {
                u32 result_count = filtered_app_count(query, query_length);
                struct drawer_geometry geometry = get_drawer_geometry(
                    screen_width, screen_height, dock_height, selected_app,
                    result_count);
                if (mouse_x >= (i32)geometry.x &&
                    mouse_x < (i32)(geometry.x + geometry.width) &&
                    mouse_y >= (i32)geometry.results_y) {
                    u32 offset_x = (u32)mouse_x - (geometry.x + 8);
                    u32 offset_y = (u32)mouse_y - geometry.results_y;
                    u32 column = offset_x / geometry.card_width;
                    u32 row = offset_y / APP_CARD_HEIGHT;
                    u32 position =
                        (geometry.first_row + row) * geometry.columns + column;
                    if ((u32)mouse_x >= geometry.x + 8 &&
                        column < geometry.columns &&
                        row < geometry.visible_rows &&
                        position < result_count) {
                        selected_app = position;
                        u32 app_id =
                            select_app(selected_app, query, query_length);
                        if (app_id == USER_APP_TERMINAL) {
                            window_open = 1;
                            window_visible = 1;
                            focused_window = -1;
                            drawer_open = 0;
                        } else if (app_id == USER_APP_THEMES) {
                            theme_picker_open = 1;
                            drawer_open = 0;
                        } else if (app_is_windowed(app_id)) {
                            i32 opened = open_app_window(
                                app_windows, &app_window_count, app_id,
                                screen_width, screen_height, dock_height);
                            if (opened >= 0) {
                                focused_window = opened;
                                drawer_open = 0;
                            } else {
                                static const char message[] =
                                    "Could not open another app window.\n";
                                append_text(log, &line_count, &log_column,
                                            message, sizeof(message) - 1);
                            }
                        } else if (app_id < APP_COUNT) {
                            static const char message[] =
                                "That app is not windowed in this prototype.\n";
                            append_text(log, &line_count, &log_column, message,
                                        sizeof(message) - 1);
                            drawer_open = 0;
                        }
                    }
                }
                if (mouse_x < (i32)geometry.x ||
                    mouse_x >= (i32)(geometry.x + geometry.width) ||
                    mouse_y < (i32)geometry.y ||
                    mouse_y >= (i32)(geometry.y + geometry.height)) {
                    drawer_open = 0;
                }
                dragging = 0;
                redraw = 1;
            } else if (clicked && mouse_y >= (i32)dock_y) {
                u32 dock_x;
                u32 dock_width;
                dock_metrics(screen_width, app_window_count, &dock_x,
                             &dock_width);
                (void)dock_width;
                u32 terminal_x = dock_x + 8;
                u32 drawer_x =
                    dock_x + 8 + (app_window_count + 1) * 48;
                if (mouse_x >= (i32)terminal_x &&
                    mouse_x < (i32)(terminal_x + 36)) {
                    window_open = 1;
                    window_visible = 1;
                    focused_window = -1;
                } else if (mouse_x >= (i32)drawer_x &&
                           mouse_x < (i32)(drawer_x + 36)) {
                    drawer_open = 1;
                    query_length = 0;
                    query[0] = '\0';
                    selected_app = 0;
                } else {
                    for (u32 index = 0; index < app_window_count; index++) {
                        u32 icon_x = dock_x + 8 + (index + 1) * 48;
                        if (mouse_x >= (i32)icon_x &&
                            mouse_x < (i32)(icon_x + 36)) {
                            focused_window = focus_app_window(
                                app_windows, app_window_count, index);
                            break;
                        }
                    }
                }
                dragging = 0;
                drag_target = -2;
                redraw = 1;
            } else if (clicked) {
                i32 hit_window = -1;
                for (i32 index = (i32)app_window_count - 1; index >= 0;
                     index--) {
                    struct app_window *window = &app_windows[index];
                    if (window->visible &&
                        !(focused_window < 0 && window_open &&
                          window_visible && mouse_x >= (i32)window_x &&
                          mouse_x < (i32)(window_x + window_width) &&
                          mouse_y >= (i32)window_y &&
                          mouse_y < (i32)(window_y + window_height)) &&
                        mouse_x >= (i32)window->x &&
                        mouse_x < (i32)(window->x + window->width) &&
                        mouse_y >= (i32)window->y &&
                        mouse_y < (i32)(window->y + window->height)) {
                        hit_window = index;
                        break;
                    }
                }
                if (hit_window >= 0) {
                    focused_window = focus_app_window(
                        app_windows, app_window_count, (u32)hit_window);
                    struct app_window *window =
                        &app_windows[focused_window];
                    u32 minimize_x = window->x + window->width - 82;
                    u32 maximize_x = window->x + window->width - 56;
                    u32 close_x = window->x + window->width - 30;
                    u32 button_y = window->y + 6;
                    if ((u32)mouse_y >= button_y &&
                        (u32)mouse_y < button_y + 20 &&
                        (u32)mouse_x >= close_x &&
                        (u32)mouse_x < close_x + 22) {
                        close_app_window(app_windows, &app_window_count,
                                         (u32)focused_window);
                        focused_window = top_visible_window(
                            app_windows, app_window_count,
                            window_open && window_visible);
                    } else if ((u32)mouse_y >= button_y &&
                               (u32)mouse_y < button_y + 20 &&
                               (u32)mouse_x >= maximize_x &&
                               (u32)mouse_x < maximize_x + 22) {
                        if (!window->maximized) {
                            window->saved_x = window->x;
                            window->saved_y = window->y;
                            window->saved_width = window->width;
                            window->saved_height = window->height;
                            window->x = 4;
                            window->y = 4;
                            window->width = screen_width - 8;
                            window->height = screen_height - dock_height - 12;
                            window->maximized = 1;
                        } else {
                            window->x = window->saved_x;
                            window->y = window->saved_y;
                            window->width = window->saved_width;
                            window->height = window->saved_height;
                            window->maximized = 0;
                        }
                    } else if ((u32)mouse_y >= button_y &&
                               (u32)mouse_y < button_y + 20 &&
                               (u32)mouse_x >= minimize_x &&
                               (u32)mouse_x < minimize_x + 22) {
                        window->visible = 0;
                        focused_window = top_visible_window(
                            app_windows, app_window_count,
                            window_open && window_visible);
                    } else if (mouse_y <
                               (i32)(window->y + APP_WINDOW_TITLE_HEIGHT)) {
                        if (!window->maximized) {
                            dragging = 1;
                            drag_target = focused_window;
                            drag_offset_x = mouse_x - (i32)window->x;
                            drag_offset_y = mouse_y - (i32)window->y;
                        }
                    } else if (window->app_id == USER_APP_BROWSER) {
                        u32 bx = window->x + 8;
                        u32 by = window->y + APP_WINDOW_TITLE_HEIGHT + 6;
                        u32 bw = window->width - 16;
                        u32 url_x = bx + 106;
                        u32 url_w = bw > 192 ? bw - 192 : 80;
                        u32 mx = (u32)mouse_x;
                        u32 my = (u32)mouse_y;
                        if (my >= by && my < by + 22) {
                            if (mx >= bx && mx < bx + 22) {
                                if (window->browser_history_pos > 0) {
                                    window->browser_history_pos--;
                                    str_copy(window->browser_url,
                                             window->browser_history[window->browser_history_pos],
                                             BROWSER_URL_MAX);
                                    window->browser_url_length = 0;
                                    while (window->browser_url[window->browser_url_length])
                                        window->browser_url_length++;
                                    browser_load(window, 0);
                                }
                            } else if (mx >= bx + 26 && mx < bx + 48) {
                                if (window->browser_history_pos + 1 < window->browser_history_count) {
                                    window->browser_history_pos++;
                                    str_copy(window->browser_url,
                                             window->browser_history[window->browser_history_pos],
                                             BROWSER_URL_MAX);
                                    window->browser_url_length = 0;
                                    while (window->browser_url[window->browser_url_length])
                                        window->browser_url_length++;
                                    browser_load(window, 0);
                                }
                            } else if (mx >= bx + 52 && mx < bx + 74) {
                                browser_load(window, 0);
                            } else if (mx >= bx + 78 && mx < bx + 100) {
                                static const char home[] = "browser://welcome";
                                str_copy(window->browser_url, home, BROWSER_URL_MAX);
                                window->browser_url_length = sizeof(home) - 1;
                                browser_load(window, 1);
                            } else if (mx >= url_x && mx < url_x + url_w) {
                                window->browser_focus = 0;
                            } else if (mx >= url_x + url_w + 4 && mx < url_x + url_w + 26) {
                                window->browser_url[0] = '\0';
                                window->browser_url_length = 0;
                                window->browser_focus = 0;
                            } else if (mx >= url_x + url_w + 30 && mx < url_x + url_w + 58) {
                                browser_load(window, 1);
                            } else if (mx >= url_x + url_w + 62 && mx < url_x + url_w + 82) {
                                if (window->browser_scroll > 0) window->browser_scroll--;
                            }
                        } else if (my >= window->y + window->height - 22 &&
                                   mx >= bx + bw - 22 && mx < bx + bw) {
                            window->browser_scroll++;
                        } else if (str_eq(window->browser_url, "browser://video")) {
                            u32 vx = bx + 8;
                            u32 vy = by + 30 + 28;
                            if (my >= vy + BROWSER_VIDEO_H + 8 &&
                                my < vy + BROWSER_VIDEO_H + 30) {
                                if (mx >= vx && mx < vx + 74) {
                                    window->browser_video_playing = !window->browser_video_playing;
                                } else if (mx >= vx + 82 && mx < vx + 160) {
                                    window->browser_video_relay = !window->browser_video_relay;
                                    browser_render_video_frame(window);
                                }
                            }
                        } else if (str_eq(window->browser_url, "browser://speedtest")) {
                            u32 content_y = by + 30;
                            if (mx >= bx + 4 && mx < bx + 100 &&
                                my >= content_y + 64 && my < content_y + 86) {
                                browser_load(window, 0);
                            }
                        } else if (str_eq(window->browser_url, "browser://chat")) {
                            u32 content_y = by + 30;
                            u32 content_h = window->y + window->height - content_y - 24;
                            u32 iy = content_y + content_h - 28;
                            u32 iw = bw > 130 ? bw - 130 : 80;
                            if (my >= iy && my < iy + 22) {
                                if (mx >= bx + 4 && mx < bx + 4 + iw) {
                                    window->browser_focus = 1;
                                } else if (mx >= bx + 8 + iw && mx < bx + 62 + iw &&
                                           window->browser_chat_input_len != 0) {
                                    if (window->browser_chat_count < BROWSER_CHAT_CAP) {
                                        u32 idx = window->browser_chat_count++;
                                        str_copy(window->browser_chat_lines[idx], "you: ",
                                                 BROWSER_CHAT_LEN);
                                        u32 p = 5;
                                        for (u32 i = 0; i < window->browser_chat_input_len &&
                                                        p + 1 < BROWSER_CHAT_LEN; i++) {
                                            window->browser_chat_lines[idx][p++] =
                                                window->browser_chat_input[i];
                                        }
                                        window->browser_chat_lines[idx][p] = '\0';
                                    }
                                    window->browser_chat_input_len = 0;
                                    window->browser_chat_input[0] = '\0';
                                } else if (mx >= bx + 66 + iw && mx < bx + 124 + iw &&
                                           net_ready() && window->browser_page) {
                                    u64 clen = 0;
                                    if (http_get("http://10.0.2.2:18080/chat",
                                                 window->browser_page, 1024, &clen) && clen > 0) {
                                        window->browser_chat_count = 0;
                                        u32 lp = 0;
                                        for (u64 ci = 0; ci < clen && window->browser_chat_count < BROWSER_CHAT_CAP; ci++) {
                                            char ch = window->browser_page[ci];
                                            if (ch == '\r') continue;
                                            if (ch == '\n') {
                                                window->browser_chat_lines[window->browser_chat_count][lp] = '\0';
                                                window->browser_chat_count++;
                                                lp = 0;
                                            } else if (lp + 1 < BROWSER_CHAT_LEN) {
                                                window->browser_chat_lines[window->browser_chat_count][lp++] = ch;
                                            }
                                        }
                                        if (lp > 0 && window->browser_chat_count < BROWSER_CHAT_CAP) {
                                            window->browser_chat_lines[window->browser_chat_count][lp] = '\0';
                                            window->browser_chat_count++;
                                        }
                                    }
                                }
                            }
                        } else {
                            for (u32 li = 0; li < window->browser_link_count; li++) {
                                if (mx >= window->browser_link_x[li] &&
                                    mx < window->browser_link_x[li] + window->browser_link_w[li] &&
                                    my >= window->browser_link_y[li] &&
                                    my < window->browser_link_y[li] + window->browser_link_h[li]) {
                                    str_copy(window->browser_url,
                                             window->browser_link_urls[li],
                                             BROWSER_URL_MAX);
                                    window->browser_url_length = 0;
                                    while (window->browser_url[window->browser_url_length])
                                        window->browser_url_length++;
                                    browser_load(window, 1);
                                    break;
                                }
                            }
                        }
                    }
                    redraw = 1;
                } else if (window_open && window_visible &&
                           mouse_x >= (i32)window_x &&
                           mouse_x < (i32)(window_x + window_width) &&
                           mouse_y >= (i32)window_y &&
                           mouse_y < (i32)(window_y + window_height)) {
                    focused_window = -1;
                    if (mouse_y < (i32)(window_y + title_height)) {
                        u32 button_y = window_y + 6;
                        u32 minimize_x = window_x + window_width - 82;
                        u32 maximize_x = window_x + window_width - 56;
                        u32 close_x = window_x + window_width - 30;
                        if ((u32)mouse_y >= button_y &&
                            (u32)mouse_y < button_y + 20 &&
                            (u32)mouse_x >= close_x &&
                            (u32)mouse_x < close_x + 22) {
                            window_open = 0;
                            window_visible = 0;
                            focused_window = top_visible_window(
                                app_windows, app_window_count, 0);
                        } else if ((u32)mouse_y >= button_y &&
                                   (u32)mouse_y < button_y + 20 &&
                                   (u32)mouse_x >= maximize_x &&
                                   (u32)mouse_x < maximize_x + 22) {
                            if (!window_maximized) {
                                saved_term_x = window_x;
                                saved_term_y = window_y;
                                saved_term_w = window_width;
                                saved_term_h = window_height;
                                window_x = 4;
                                window_y = 4;
                                window_width = screen_width - 8;
                                window_height = screen_height - dock_height - 12;
                                window_maximized = 1;
                            } else {
                                window_x = saved_term_x;
                                window_y = saved_term_y;
                                window_width = saved_term_w;
                                window_height = saved_term_h;
                                window_maximized = 0;
                            }
                        } else if ((u32)mouse_y >= button_y &&
                                   (u32)mouse_y < button_y + 20 &&
                                   (u32)mouse_x >= minimize_x &&
                                   (u32)mouse_x < minimize_x + 22) {
                            window_visible = 0;
                            focused_window = top_visible_window(
                                app_windows, app_window_count, 0);
                        } else if (!window_maximized) {
                            dragging = 1;
                            drag_target = -1;
                            drag_offset_x = mouse_x - (i32)window_x;
                            drag_offset_y = mouse_y - (i32)window_y;
                        }
                    }
                    redraw = 1;
                } else {
                    dragging = 0;
                    drag_target = -2;
                }
            }

            if (dragging && button_down) {
                i32 next_x = mouse_x - drag_offset_x;
                i32 next_y = mouse_y - drag_offset_y;
                u32 target_width = window_width;
                u32 target_height = window_height;
                u32 *target_x = &window_x;
                u32 *target_y = &window_y;
                if (drag_target >= 0 &&
                    (u32)drag_target < app_window_count) {
                    target_width = app_windows[drag_target].width;
                    target_height = app_windows[drag_target].height;
                    target_x = &app_windows[drag_target].x;
                    target_y = &app_windows[drag_target].y;
                }
                i32 max_x = (i32)(screen_width - target_width);
                i32 max_y = (i32)(screen_height - dock_height -
                                  target_height - 8);
                if (next_x < 0) next_x = 0;
                if (next_x > max_x) next_x = max_x;
                if (next_y < 0) next_y = 0;
                if (next_y > max_y) next_y = max_y;
                if ((u32)next_x != *target_x || (u32)next_y != *target_y) {
                    *target_x = (u32)next_x;
                    *target_y = (u32)next_y;
                    window_moved = 1;
                    redraw = 1;
                }
            }
            if (!button_down) {
                drag_finished = dragging;
                if (dragging && drag_target >= 0) {
                    redraw = 1;
                }
                dragging = 0;
                drag_target = -2;
            }
            left_button_down = button_down;
        }

        u64 key = syscall6(USER_SYSCALL_KEY_EVENT, 0, 0, 0, 0, 0, 0);
        u32 key_pressed = (key & USER_EVENT_AVAILABLE) &&
                          (key & USER_KEY_PRESSED);
        char character = (char)((key >> 16) & 0xFF);
        u32 scancode = (u32)(key >> USER_KEY_SCANCODE_SHIFT) & 0xFF;
        u32 key_extended = (key & USER_KEY_EXTENDED) != 0;
        if (update_app_windows(
                app_windows, app_window_count, focused_window, scancode,
                character, key_pressed && !drawer_open && !theme_picker_open,
                key_extended)) {
            redraw = 1;
        }
        if (key_pressed) {
            if (theme_picker_open) {
                if (character == '1') {
                    theme_mode = 0;
                    select_theme(&theme, theme_mode, theme_seed);
                    theme_picker_open = 0;
                    redraw = 1;
                } else if (character == '2') {
                    theme_mode = 1;
                    select_theme(&theme, theme_mode, theme_seed);
                    theme_picker_open = 0;
                    redraw = 1;
                } else if (character == '3') {
                    theme_mode = 2;
                    theme_seed = theme_seed * 1664525 + 1013904223 +
                                 (u32)uptime_milliseconds();
                    select_theme(&theme, theme_mode, theme_seed);
                    theme_picker_open = 0;
                    redraw = 1;
                } else if (scancode == 0x01 || character == 27) {
                    theme_picker_open = 0;
                    redraw = 1;
                }
            } else if (drawer_open) {
                if (character == 27) {
                    drawer_open = 0;
                    redraw = 1;
                } else if (character == '\n') {
                    u32 app_id =
                        select_app(selected_app, query, query_length);
                    if (app_id == USER_APP_TERMINAL) {
                        window_open = 1;
                        window_visible = 1;
                        focused_window = -1;
                        drawer_open = 0;
                    } else if (app_id == USER_APP_THEMES) {
                        theme_picker_open = 1;
                        drawer_open = 0;
                    } else if (app_is_windowed(app_id)) {
                        i32 opened = open_app_window(
                            app_windows, &app_window_count, app_id,
                            screen_width, screen_height, dock_height);
                        if (opened >= 0) {
                            focused_window = opened;
                            drawer_open = 0;
                        } else {
                            static const char message[] =
                                "Could not open another app window.\n";
                            append_text(log, &line_count, &log_column,
                                        message, sizeof(message) - 1);
                        }
                    } else if (app_id < APP_COUNT) {
                        static const char message[] =
                            "That app is not windowed in this prototype.\n";
                        append_text(log, &line_count, &log_column, message,
                                    sizeof(message) - 1);
                        drawer_open = 0;
                    }
                    redraw = 1;
                } else if (character == '\b' && query_length != 0) {
                    query[--query_length] = '\0';
                    selected_app = 0;
                    redraw = 1;
                } else if (character >= 32 && character <= 126 &&
                           query_length + 1 < APP_SEARCH_MAX) {
                    query[query_length++] = character;
                    query[query_length] = '\0';
                    selected_app = 0;
                    redraw = 1;
                } else if (key & USER_KEY_EXTENDED) {
                    u32 result_count = filtered_app_count(query, query_length);
                    u32 columns =
                        (min_u32(screen_width - 32, 560) - 24) / 146;
                    if (columns == 0) {
                        columns = 1;
                    }
                    if (columns > 3) {
                        columns = 3;
                    }
                    if (result_count != 0 && scancode == 0x48) {
                        if (selected_app >= columns) {
                            selected_app -= columns;
                        } else {
                            while (selected_app + columns < result_count) {
                                selected_app += columns;
                            }
                        }
                        redraw = 1;
                    } else if (result_count != 0 && scancode == 0x50) {
                        selected_app = (selected_app + columns) % result_count;
                        redraw = 1;
                    } else if (result_count != 0 && scancode == 0x4B) {
                        selected_app = selected_app == 0
                                           ? result_count - 1
                                           : selected_app - 1;
                        redraw = 1;
                    } else if (result_count != 0 && scancode == 0x4D) {
                        selected_app = (selected_app + 1) % result_count;
                        redraw = 1;
                    }
                }
            } else if (character == '\t') {
                drawer_open = 1;
                query_length = 0;
                query[0] = '\0';
                selected_app = 0;
                redraw = 1;
            } else if (focused_window >= 0 && character == 27) {
                close_app_window(app_windows, &app_window_count,
                                 (u32)focused_window);
                focused_window = top_visible_window(
                    app_windows, app_window_count,
                    window_open && window_visible);
                redraw = 1;
            } else if (focused_window == -1 &&
                       !(key & USER_KEY_EXTENDED) && window_open &&
                       window_visible && character == '\n') {
                append_text(log, &line_count, &log_column, "> ", 2);
                append_text(log, &line_count, &log_column, input,
                            input_length);
                append_char(log, &line_count, &log_column, '\n');
                input[input_length] = '\0';
                if (input_length == 5 && input[0] == 'c' &&
                    input[1] == 'l' && input[2] == 'e' &&
                    input[3] == 'a' && input[4] == 'r') {
                    clear_log(log, &line_count, &log_column);
                } else if (input_length == 3 && input[0] == 'g' &&
                           input[1] == 'u' && input[2] == 'i') {
                    static const char message[] =
                        "The GUI is already running.\n";
                    append_text(log, &line_count, &log_column, message,
                                sizeof(message) - 1);
                } else if (input_equals(input, "theme dark")) {
                    theme_mode = 0;
                    select_theme(&theme, theme_mode, theme_seed);
                    static const char message[] = "Theme: dark.\n";
                    append_text(log, &line_count, &log_column, message,
                                sizeof(message) - 1);
                } else if (input_equals(input, "theme light")) {
                    theme_mode = 1;
                    select_theme(&theme, theme_mode, theme_seed);
                    static const char message[] = "Theme: light.\n";
                    append_text(log, &line_count, &log_column, message,
                                sizeof(message) - 1);
                } else if (input_equals(input, "theme stupid")) {
                    theme_mode = 2;
                    theme_seed = theme_seed * 1664525 + 1013904223 +
                                 (u32)uptime_milliseconds();
                    select_theme(&theme, theme_mode, theme_seed);
                    static const char message[] =
                        "Theme: stupid (random colors).\n";
                    append_text(log, &line_count, &log_column, message,
                                sizeof(message) - 1);
                } else if (input_equals(input, "theme")) {
                    static const char message[] =
                        "Usage: theme dark|light|stupid\n";
                    append_text(log, &line_count, &log_column, message,
                                sizeof(message) - 1);
                } else if (input_length != 0) {
                    for (u32 index = 0; index < sizeof(response); index++) {
                        response[index] = '\0';
                    }
                    u64 output_length = syscall6(
                        USER_SYSCALL_SHELL_COMMAND, (u64)input,
                        (u64)response, sizeof(response), 0, 0, 0);
                    if (output_length == (u64)-1) {
                        static const char message[] =
                            "Command failed.\n";
                        append_text(log, &line_count, &log_column, message,
                                    sizeof(message) - 1);
                        output_length = 0;
                    } else if (output_length & USER_GUI_APP_LAUNCH_MARKER) {
                        u32 app_id =
                            (u32)(output_length & ~USER_GUI_APP_LAUNCH_MARKER);
                        if (app_is_windowed(app_id)) {
                            i32 opened = open_app_window(
                                app_windows, &app_window_count, app_id,
                                screen_width, screen_height, dock_height);
                            if (opened >= 0) {
                                focused_window = opened;
                                static const char message[] =
                                    "Launching app in the desktop.\n";
                                append_text(log, &line_count, &log_column,
                                            message, sizeof(message) - 1);
                            } else {
                                static const char message[] =
                                    "Could not open another app window.\n";
                                append_text(log, &line_count, &log_column,
                                            message, sizeof(message) - 1);
                            }
                        } else {
                            static const char message[] =
                                "That app is not windowed in this prototype.\n";
                            append_text(log, &line_count, &log_column, message,
                                        sizeof(message) - 1);
                        }
                        output_length = 0;
                    } else if (output_length > sizeof(response)) {
                        output_length = sizeof(response);
                    }
                    append_text(log, &line_count, &log_column, response,
                                (u32)output_length);
                }
                input_length = 0;
                input[0] = '\0';
                redraw = 1;
            } else if (focused_window == -1 &&
                       !(key & USER_KEY_EXTENDED) && window_open &&
                       window_visible && character == '\b' &&
                       input_length != 0) {
                input[--input_length] = '\0';
                redraw = 1;
            } else if (focused_window == -1 &&
                       !(key & USER_KEY_EXTENDED) && window_open &&
                       window_visible && character >= 32 && character <= 126 &&
                       input_length + 1 < MAX_INPUT) {
                input[input_length++] = character;
                input[input_length] = '\0';
                redraw = 1;
            }
        }

        if (redraw) {
            hide_cursor();
            draw_desktop(screen_width, screen_height, dock_height, title_height,
                         window_x, window_y, &theme, window_width,
                         window_height, window_open, window_visible,
                         app_windows, app_window_count, focused_window,
                         drawer_open, theme_picker_open, query, query_length,
                         selected_app, log, line_count, input, input_length);
        } else if (window_moved || drag_finished) {
            hide_cursor();
            if (window_moved) {
                u32 restore_x =
                    previous_window_x > 2 ? previous_window_x - 2 : 0;
                u32 restore_y =
                    previous_window_y > 2 ? previous_window_y - 2 : 0;
                u32 restore_right = previous_window_x + window_width + 2;
                u32 restore_bottom = previous_window_y + window_height + 2;
                if (restore_right > screen_width) {
                    restore_right = screen_width;
                }
                if (restore_bottom > screen_height) {
                    restore_bottom = screen_height;
                }
                fill_rect(restore_x, restore_y, restore_right - restore_x,
                          restore_bottom - restore_y, theme.desktop);
            }
            if (dragging) {
                draw_drag_outline(&theme, title_height, window_x, window_y,
                                 window_width, window_height);
            } else {
                draw_terminal_window(&theme, title_height, window_x, window_y,
                                    window_width, window_height, log,
                                    line_count, input, input_length);
            }
        }
        if (redraw || window_moved || drag_finished || cursor_moved) {
            show_cursor(mouse_x, mouse_y);
            present_frame();
        }
        __asm__ volatile("pause");
    }
}
