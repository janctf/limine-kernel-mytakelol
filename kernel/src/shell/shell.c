#include "shell.h"
#include "../graphics/graphics.h"
#include "../keyboard/keyboard.h"
#include "../mouse/mouse.h"
#include "../snake/snake.h"
#include "../pong/pong.h"
#include "../tetris/tetris.h"
#include "../apps/fun_apps.h"
#include "../demo3d/demo3d.h"
#include "../usermode/usermode.h"
#include "../usermode/user_syscall.h"
#include "../cpu/cpuid.h"
#include "../mm/pmm.h"
#include "../terminal/font.h"
#include "../terminal/terminal.h"
#include "../rust/network.h"
#include <stdbool.h>
#include <stdint.h>

#define MAX_COLUMNS 160
#define MAX_ROWS 64
#define MAX_INPUT 128
#define COLOR_BACKGROUND 0x101820
#define COLOR_TEXT 0xFFFFFF
#define COLOR_ACCENT 0x7CFC9A
static char history[MAX_ROWS][MAX_COLUMNS];
static uint32_t history_count;
static uint32_t history_column;
static uint32_t columns;
static uint32_t rows;
static char input[MAX_INPUT];
static uint32_t input_length;
static char *capture_output;
static size_t capture_capacity;
static size_t capture_length;
static uint32_t gui_requested_app;

static void keyboard_test_run(void);
static void editor_run(void);
static void fastfetch_run(void);

static void clear_framebuffer(void) {
    for (uint32_t y = 0; y < (uint32_t)height; y++) {
        for (uint32_t x = 0; x < (uint32_t)width; x++) {
            put_pixel(x, y, COLOR_BACKGROUND);
        }
    }
}

static void scroll_history(void) {
    for (uint32_t row = 1; row < MAX_ROWS; row++) {
        for (uint32_t column = 0; column < MAX_COLUMNS; column++) {
            history[row - 1][column] = history[row][column];
        }
    }
    for (uint32_t column = 0; column < MAX_COLUMNS; column++) {
        history[MAX_ROWS - 1][column] = '\0';
    }
    if (history_count != 0) {
        history_count--;
    }
}

static void write_output(const char *text) {
    if (capture_output != NULL) {
        while (*text && capture_length + 1 < capture_capacity) {
            capture_output[capture_length++] = *text++;
        }
        if (capture_capacity != 0) {
            capture_output[capture_length] = '\0';
        }
        return;
    }

    while (*text) {
        char character = *text++;
        if (character == '\r') {
            continue;
        }
        if (character == '\n') {
            history_column = 0;
            if (history_count + 1 >= MAX_ROWS) {
                scroll_history();
            }
            history_count++;
            continue;
        }
        if (history_count >= MAX_ROWS) {
            scroll_history();
        }
        history[history_count][history_column++] = character;
        if (history_column >= columns) {
            history_column = 0;
            if (history_count + 1 >= MAX_ROWS) {
                scroll_history();
            }
            history_count++;
        } else {
            history[history_count][history_column] = '\0';
        }
    }
}

void shell_write_output(const char *text) {
    write_output(text);
}

static void render_shell(void) {
    clear_framebuffer();
    uint32_t visible_history = rows > 1 ? rows - 1 : 0;
    uint32_t first = history_count > visible_history
                         ? history_count - visible_history
                         : 0;
    uint32_t y = 0;
    for (uint32_t line = first; line < history_count && y < rows; line++, y++) {
        for (uint32_t x = 0; x < columns && history[line][x]; x++) {
            put_char(x, y, history[line][x], COLOR_TEXT, COLOR_BACKGROUND);
        }
    }
    if (y >= rows) {
        y = rows - 1;
    }
    put_char(0, y, '>', COLOR_ACCENT, COLOR_BACKGROUND);
    put_char(1, y, ' ', COLOR_TEXT, COLOR_BACKGROUND);
    for (uint32_t x = 0; x < input_length && x + 2 < columns; x++) {
        put_char(x + 2, y, input[x], COLOR_TEXT, COLOR_BACKGROUND);
    }
    if (input_length + 2 < columns) {
        put_char(input_length + 2, y, '_', COLOR_ACCENT, COLOR_BACKGROUND);
    }
    graphics_fpscounter_present();
}

static uint32_t prompt_row(void) {
    return history_count < rows - 1 ? history_count : rows - 1;
}

static void render_prompt_input(void) {
    uint32_t y = prompt_row();
    put_char(0, y, '>', COLOR_ACCENT, COLOR_BACKGROUND);
    put_char(1, y, ' ', COLOR_TEXT, COLOR_BACKGROUND);
    for (uint32_t x = 0; x < input_length && x + 2 < columns; x++) {
        put_char(x + 2, y, input[x], COLOR_TEXT, COLOR_BACKGROUND);
    }
    if (input_length + 2 < columns) {
        put_char(input_length + 2, y, '_', COLOR_ACCENT, COLOR_BACKGROUND);
    }
    graphics_fpscounter_present();
}

static bool string_equals(const char *left, const char *right) {
    while (*left && *left == *right) {
        left++;
        right++;
    }
    return *left == '\0' && *right == '\0';
}

static bool string_starts_with(const char *value, const char *prefix) {
    while (*prefix) {
        if (*value++ != *prefix++) {
            return false;
        }
    }
    return true;
}

static bool parse_ipv4_address(const char *text, uint32_t *address) {
    uint32_t parsed = 0;
    for (uint32_t part = 0; part < 4; part++) {
        uint32_t value = 0;
        uint32_t digits = 0;
        while (*text >= '0' && *text <= '9') {
            if (digits == 3) return false;
            value = value * 10 + (uint32_t)(*text++ - '0');
            digits++;
        }
        if (digits == 0 || value > 255) return false;
        parsed = (parsed << 8) | value;
        if (part < 3) {
            if (*text++ != '.') return false;
        } else if (*text != '\0') {
            return false;
        }
    }
    *address = parsed;
    return true;
}

static bool parse_run_app(const char *command, const char *app) {
    const char prefix[] = "run ";
    for (uint32_t i = 0; i < sizeof(prefix) - 1; i++) {
        if (command[i] != prefix[i]) {
            return false;
        }
    }
    return string_equals(command + sizeof(prefix) - 1, app);
}

static uint32_t gui_app_for_command(const char *command) {
    if (parse_run_app(command, "snake")) return USER_APP_SNAKE;
    if (parse_run_app(command, "pong")) return USER_APP_PONG;
    if (parse_run_app(command, "tetris")) return USER_APP_TETRIS;
    if (parse_run_app(command, "3d")) return USER_APP_3D;
    if (parse_run_app(command, "keyboard")) return USER_APP_KEYBOARD;
    if (parse_run_app(command, "editor")) return USER_APP_EDITOR;
    if (parse_run_app(command, "fastfetch") ||
        parse_run_app(command, "neofetch")) return USER_APP_FASTFETCH;
    if (parse_run_app(command, "particles")) return USER_APP_PARTICLE;
    if (parse_run_app(command, "life")) return USER_APP_LIFE;
    if (parse_run_app(command, "physics")) return USER_APP_PHYSICS;
    if (parse_run_app(command, "calculator")) return USER_APP_CALCULATOR;
    if (parse_run_app(command, "browser")) return USER_APP_BROWSER;
    return UINT32_MAX;
}

bool shell_request_gui_app(uint64_t app_id) {
    if (gui_requested_app != 0 || app_id < USER_APP_SNAKE ||
        app_id > USER_APP_BROWSER ||
        (app_id == USER_APP_DOOM && !user_mode_doom_available())) {
        return false;
    }
    gui_requested_app = (uint32_t)app_id;
    return true;
}

bool shell_gui_app_pending(void) {
    return gui_requested_app != 0;
}

uint32_t shell_take_gui_app_request(void) {
    uint32_t app_id = gui_requested_app;
    gui_requested_app = 0;
    return app_id == 0 ? UINT32_MAX : app_id;
}

static void run_gui_app(uint32_t app_id) {
    graphics_cursor_hide();
    render_shell();
    switch (app_id) {
        case USER_APP_SNAKE:
            snake_run();
            write_output("Snake closed.\n");
            break;
        case USER_APP_PONG:
            pong_run();
            write_output("Pong closed.\n");
            break;
        case USER_APP_TETRIS:
            tetris_run();
            write_output("Tetris closed.\n");
            break;
        case USER_APP_3D:
            demo3d_run();
            write_output("3D demo closed. The cube has returned to flatland.\n");
            break;
        case USER_APP_KEYBOARD:
            keyboard_test_run();
            write_output("Keyboard test closed.\n");
            break;
        case USER_APP_EDITOR:
            editor_run();
            write_output("Editor closed. Nothing was saved.\n");
            break;
        case USER_APP_FASTFETCH:
            fastfetch_run();
            write_output("Fastfetch closed.\n");
            break;
        case USER_APP_PARTICLE:
            particle_simulator_run();
            write_output("Particle simulator closed.\n");
            break;
        case USER_APP_LIFE:
            game_of_life_run();
            write_output("Game of Life closed.\n");
            break;
        case USER_APP_PHYSICS:
            physics_sandbox_run();
            write_output("Physics sandbox closed.\n");
            break;
        case USER_APP_CALCULATOR:
            calculator_run();
            write_output("Calculator closed.\n");
            break;
        case USER_APP_DOOM:
            user_mode_run_doom();
            write_output("Doom closed.\n");
            break;
        default:
            write_output("That app is not available.\n");
            break;
    }
}

static void run_gui_session(void) {
    for (;;) {
        user_mode_run_gui();
        uint32_t app_id = shell_take_gui_app_request();
        if (app_id == UINT32_MAX) {
            return;
        }
        run_gui_app(app_id);
    }
}

static void keyboard_test_run(void) {
    clear_framebuffer();
    terminal_init(false);
    print("KEYBOARD TEST - press keys to see their events\n");
    print("Ctrl+C returns to the terminal\n");
    print("Last key: (waiting)\n");

    struct keyboard_event event;
    for (;;) {
        if (keyboard_read_event(&event)) {
            if (keyboard_take_app_exit()) {
                return;
            }
            if (event.pressed) {
                for (uint32_t x = 10; x < columns; x++) {
                    put_char(x, 2, ' ', COLOR_TEXT, COLOR_BACKGROUND);
                }
                if (event.character >= 32 && event.character <= 126) {
                    put_char(10, 2, event.character, COLOR_ACCENT,
                             COLOR_BACKGROUND);
                } else {
                    static const char hex[] = "0123456789ABCDEF";
                    put_char(10, 2, hex[event.scancode >> 4], COLOR_ACCENT,
                             COLOR_BACKGROUND);
                    put_char(11, 2, hex[event.scancode & 0x0F], COLOR_ACCENT,
                             COLOR_BACKGROUND);
                }
                put_char(14, 2, event.extended ? 'E' : ' ', COLOR_TEXT,
                         COLOR_BACKGROUND);
                put_char(16, 2, 'D', COLOR_TEXT, COLOR_BACKGROUND);
                put_char(17, 2, 'N', COLOR_TEXT, COLOR_BACKGROUND);
            } else {
                put_char(16, 2, 'U', COLOR_TEXT, COLOR_BACKGROUND);
                put_char(17, 2, 'P', COLOR_TEXT, COLOR_BACKGROUND);
            }
            graphics_fpscounter_present();
        } else {
            __asm__ volatile("pause");
        }
    }
}

static void editor_run(void) {
    clear_framebuffer();
    terminal_init(false);
    print("TEXT EDITOR - temporary buffer, nothing is saved\n");
    print("Type text. Ctrl+C returns to the terminal.\n\n");

    uint32_t editor_columns = columns;
    uint32_t editor_rows = rows > 3 ? rows - 3 : 1;
    if (editor_columns == 0 || editor_rows == 0) {
        return;
    }
    uint32_t x = 0;
    uint32_t y = 0;
    // A scratchpad in RAM: the disk driver is welcome to enjoy its day off.
    static char editor_buffer[MAX_ROWS][MAX_COLUMNS];
    for (uint32_t row = 0; row < MAX_ROWS; row++) {
        for (uint32_t column = 0; column < MAX_COLUMNS; column++) {
            editor_buffer[row][column] = '\0';
        }
    }
    put_char(x, y + 3, '_', COLOR_ACCENT, COLOR_BACKGROUND);
    graphics_fpscounter_present();

    for (;;) {
        struct keyboard_event event;
        if (!keyboard_read_event(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        if (keyboard_take_app_exit()) {
            return;
        }
        if (!event.pressed) {
            continue;
        }
        put_char(x, y + 3, editor_buffer[y][x] ? editor_buffer[y][x] : ' ',
                 COLOR_TEXT, COLOR_BACKGROUND);
        if (event.character == '\b') {
            if (x != 0) {
                x--;
            } else if (y != 0) {
                y--;
                x = editor_columns - 1;
            }
            editor_buffer[y][x] = '\0';
            put_char(x, y + 3, '_', COLOR_ACCENT, COLOR_BACKGROUND);
            graphics_fpscounter_present();
            continue;
        }
        if (event.character == '\n') {
            x = 0;
            y++;
            if (y >= editor_rows) {
                for (uint32_t row = 1; row < editor_rows; row++) {
                    for (uint32_t column = 0; column < editor_columns; column++) {
                        editor_buffer[row - 1][column] = editor_buffer[row][column];
                    }
                }
                for (uint32_t column = 0; column < editor_columns; column++) {
                    editor_buffer[editor_rows - 1][column] = '\0';
                }
                clear_framebuffer();
                terminal_init(false);
                print("TEXT EDITOR - temporary buffer, nothing is saved\n");
                print("Type text. Ctrl+C returns to the terminal.\n\n");
                for (uint32_t row = 0; row < editor_rows; row++) {
                    for (uint32_t column = 0;
                         column < editor_columns && editor_buffer[row][column];
                         column++) {
                        put_char(column, row + 3, editor_buffer[row][column],
                                 COLOR_TEXT, COLOR_BACKGROUND);
                    }
                }
                y = editor_rows - 1;
            }
            put_char(x, y + 3, '_', COLOR_ACCENT, COLOR_BACKGROUND);
            graphics_fpscounter_present();
            continue;
        }
        if (event.character < 32 || event.character > 126) {
            put_char(x, y + 3, '_', COLOR_ACCENT, COLOR_BACKGROUND);
            graphics_fpscounter_present();
            continue;
        }
        editor_buffer[y][x] = event.character;
        put_char(x, y + 3, event.character, COLOR_TEXT, COLOR_BACKGROUND);
        x++;
        if (x >= editor_columns) {
            x = 0;
            y++;
            if (y >= editor_rows) {
                for (uint32_t row = 1; row < editor_rows; row++) {
                    for (uint32_t column = 0; column < editor_columns; column++) {
                        editor_buffer[row - 1][column] = editor_buffer[row][column];
                    }
                }
                for (uint32_t column = 0; column < editor_columns; column++) {
                    editor_buffer[editor_rows - 1][column] = '\0';
                }
                clear_framebuffer();
                terminal_init(false);
                print("TEXT EDITOR - temporary buffer, nothing is saved\n");
                print("Type text. Ctrl+C returns to the terminal.\n\n");
                for (uint32_t row = 0; row < editor_rows; row++) {
                    for (uint32_t column = 0;
                         column < editor_columns && editor_buffer[row][column];
                         column++) {
                        put_char(column, row + 3, editor_buffer[row][column],
                                 COLOR_TEXT, COLOR_BACKGROUND);
                    }
                }
                y = editor_rows - 1;
            }
        }
        put_char(x, y + 3, '_', COLOR_ACCENT, COLOR_BACKGROUND);
        graphics_fpscounter_present();
    }
}

static void draw_neofetch_small_text(uint32_t x, uint32_t y,
                                     const char *text, uint32_t color) {
    const uint32_t glyph_width = width < 900 ? 3 : 6;
    const uint32_t glyph_height = width < 900 ? 4 : 8;
    const unsigned char *glyphs = font + 4;

    for (uint32_t character = 0; text[character]; character++) {
        const unsigned char *glyph =
            glyphs + (uint8_t)text[character] * 16;
        for (uint32_t row = 0; row < glyph_height; row++) {
            uint32_t pixel_y = y + row;
            if (pixel_y >= height) {
                continue;
            }
            uint8_t bits = glyph[(row * 16) / glyph_height];
            for (uint32_t column = 0; column < glyph_width; column++) {
                uint32_t pixel_x = x + character * glyph_width + column;
                uint32_t source_x = (column * 8) / glyph_width;
                if (pixel_x < width && (bits & (0x80 >> source_x))) {
                    put_pixel(pixel_x, pixel_y, color);
                }
            }
        }
    }
}

static void draw_neofetch_detail(uint32_t column, uint32_t row,
                                 const char *label, const char *value) {
    uint32_t x = column;
    while (*label && x < columns) {
        put_char(x++, row, *label++, COLOR_ACCENT, COLOR_BACKGROUND);
    }
    if (x < columns) {
        put_char(x++, row, ':', COLOR_ACCENT, COLOR_BACKGROUND);
    }
    if (x < columns) {
        put_char(x++, row, ' ', COLOR_TEXT, COLOR_BACKGROUND);
    }
    while (*value && x < columns) {
        put_char(x++, row, *value++, COLOR_TEXT, COLOR_BACKGROUND);
    }
}

static void draw_neofetch_art_line(uint32_t line, const char *text) {
    uint32_t glyph_height = width < 900 ? 4 : 8;
    draw_neofetch_small_text(8, 8 + line * glyph_height, text, COLOR_ACCENT);
}

// Asser forced me to add this, I didn't consent to it, but I guess it makes sense to have it here.
static void format_u64(uint64_t value, char *buffer) {
    char reversed[20];
    uint32_t length = 0;
    do {
        reversed[length++] = '0' + value % 10;
        value /= 10;
    } while (value != 0 && length < sizeof(reversed));
    for (uint32_t i = 0; i < length; i++) {
        buffer[i] = reversed[length - i - 1];
    }
    buffer[length] = '\0';
}

static void append_text(char *destination, const char *text) {
    while (*destination) {
        destination++;
    }
    while (*text) {
        *destination++ = *text++;
    }
    *destination = '\0';
}

static void read_cpu_brand(char *brand) {
    cpuid_regs_t regs;
    cpuid(0x80000000, 0, &regs);
    if (regs.eax < 0x80000004) {
        append_text(brand, "Unknown CPU");
        return;
    }

    uint32_t index = 0;
    for (uint32_t leaf = 0x80000002; leaf <= 0x80000004; leaf++) {
        cpuid(leaf, 0, &regs);
        const uint32_t words[] = {regs.eax, regs.ebx, regs.ecx, regs.edx};
        for (uint32_t word = 0; word < 4; word++) {
            for (uint32_t byte = 0; byte < 4; byte++) {
                brand[index++] = (char)(words[word] >> (byte * 8));
            }
        }
    }
    brand[index] = '\0';

    uint32_t first = 0;
    while (brand[first] == ' ') {
        first++;
    }
    if (first != 0) {
        uint32_t offset = 0;
        while (brand[first + offset]) {
            brand[offset] = brand[first + offset];
            offset++;
        }
        brand[offset] = '\0';
    }
    while (index != 0 && brand[index - 1] == ' ') {
        brand[--index] = '\0';
    }
}
// We have our reasons to add this.
static void fastfetch_run(void) {
    static const char *const logo[] = {
        "                                      ---------------",
        "                                 -++==-----------------==-",
        "                                ****+-----------------=+***+",
        "                                **+=---------:..:------=+**@",
        "                                +==-------*@@@@@@@@@@*==+**@",
        "                             -@@@@@@@*++*@@@@@@@@@@@@@%****@",
        "                            @@@@@@@@@@@**@@@@@@*++*%#@@****@",
        "                           *@@@*-*@@@@@=*@@@@=@@@@@  @@@***@",
        "                           -@@@@@@- @@@ -*@@*@@@@@@@.+@@@**%",
        "                            @@@@@@*.*@* -+**%@@@@@@@%@*:-=*@",
        "                            @@@@@@@@@#=:-++==*@@@@@*-  :--*@.",
        "                           :+*@@@*++*%-.-+**+===-----==***%@:",
        "                          .%*=--=**@#*------*@@@@@@@@@@@@@@@-",
        "                           *@@@@@@@@@@@@@@@@@**@@@@@@@@@@@@@-",
        "                            +@@@@@@*@@@@@@@@=  .+@@@@@@@@@@@=",
        "                              #*@@@%@@@@@@@@@@@@@%*%@@@@@@@@+",
        "                               :*@@@@@@@@@***%@@*+**#@@@@@@@+",
        "                                -@@@@@@@@@@@@@*++***%@@@@@@@+",
        "                                 :@@@@@@@@**+++***%@@#%@@@@@*",
        "                                  @@@@@@@@%%#@@@@@@%***#@@@@*",
        "                                 .%@@@@@@@@@@@@@#*******#%@@*",
        "                                 -+@@@@@@@@@@#***********--*+",
        "                                 #=@@@@@@@#************@@***=",
        "                                #@*@@@@@%************%%@@@**-",
        "                                @@@#@@@@*************%%@@@**=",
        "                                @@@+@@@@#************#%@@@@**",
        "                                @@@+@@@@@%#***********%@@@@%*+",
        "                               :@@@+@@@@@@%##*********#@@@%-+=",
        "                               %@@@@@@@@@%%#**********#@@@*=+",
        "                               @@@@@@@@@@%%##*********#@@%=+:",
        "                               *@@@@@@@@@%%###*******#%@@*+*",
        "                               @@+ @@@@@@@%%%###**###%@@*-*.",
        "                               =@+ @@@@@@@%%%#######%#****#",
        "                              .@%@@@@@@@@@@%%%%#####*@@@*%@",
        "                               @@%@@@@@@@@@@%%###%@@@@@*@@@",
        "                               .*#@@@@@@@@@@@%%%%@@@@@@@@",
        "                              :+*@+ @@@@@@@*..=%@@@@@@@=",
        "                             =+*@:  %@@@@@@     @@@%@@@",
        "                           .+*#%    +@@@@@@     #****@%",
        "                          ++*%*     :@#@@@@     *****@*",
        "                        =+**@+      :@*#@@@     *****@*",
        "                       +++*@:       =@**@@@     -****@+",
        "                     =++*%@          @@@@@%      %@@@@*",
        "                    +++*@*           @@@@@@      *@@@@@",
        "                  +++*#@=            #@@@@@      :@@@%@-",
        "                =****@@.              @@@@@       @@%@@*",
        "              -**+*#@@                #@@@@:      #@@@@*",
        "            -*****@@#                 :@@@@*      *@@@@=",
        "          .******@@*                   @@@@*      +@@@@",
        "         ******%@@+                    @@@@#      .@@@@",
        "       *******%@@.                     @%@@@       @@@@",
        "     :******#@@@                      -**%@@%     +%%%@@",
        "    *#****#%@@*                      -+**%@@@@    *+**@*",
        "  =#*****%@@@=                    :-=****%@@@@@@ -=+***@=",
        " #@%**#%@@@@          .**+=-:::--=+****@@@@@@@@*-==+*****",
        "#@@@@@@@@@%          ***+***+=+*****@@@@@@#***===++++++**+",
        "   +@@@@@           :@@#******#@@@@@:       -+********+***+",
        "                        *%@%%*.           :=**#***@**@*#@*@:",
        "                                          #@@@**@@**#*-+: ",
    };
    const uint32_t details_column = width < 1400 ? width / 16 : 82;
    char screen_size[32] = {0};
    char number[24];
    char memory[32] = {0};
    char cpu_brand[49] = {0};

    clear_framebuffer();
    terminal_init(false);
    for (uint32_t row = 0; row < sizeof(logo) / sizeof(logo[0]); row++) {
        draw_neofetch_art_line(row, logo[row]);
    }
// I feel like theres a better way to do this
    format_u64(width, screen_size);
    append_text(screen_size, "x");
    format_u64(height, number);
    append_text(screen_size, number);

    draw_neofetch_detail(details_column, 2, "OS", "Tung Tung Larp OS");
    draw_neofetch_detail(details_column, 3, "Kernel", "ttlOS-0.1");
    draw_neofetch_detail(details_column, 4, "Screen", screen_size);

    format_u64(pmm_get_usable_memory_bytes() / (1024 * 1024), memory);
    append_text(memory, " MiB usable");
    draw_neofetch_detail(details_column, 5, "Memory", memory);

    read_cpu_brand(cpu_brand);
    draw_neofetch_detail(details_column, 6, "CPU", cpu_brand);
    graphics_fpscounter_present();

    for (;;) {
        struct keyboard_event event;
        if (!keyboard_read_event(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        if (keyboard_take_app_exit()) {
            return;
        }
    }
}

static void clear_history(void) {
    for (uint32_t row = 0; row < MAX_ROWS; row++) {
        for (uint32_t column = 0; column < MAX_COLUMNS; column++) {
            history[row][column] = '\0';
        }
    }
    history_count = 0;
    history_column = 0;
    input_length = 0;
}

static void execute_command(void) {
    input[input_length] = '\0';
    if (capture_output == NULL) {
        write_output("> ");
        write_output(input);
        write_output("\n");
    }

    if (string_equals(input, "help")) {
        write_output("Commands: help, cmds, apps, run <app>, gui, fpscounter, clear\n");
        write_output("Apps: snake, pong, tetris, 3d, keyboard, editor,\n");
        write_output("      fastfetch, particles, life, physics, calculator, browser\n");
        write_output("      browser, userspace, doom. GUI: theme dark|light|stupid\n");
        write_output("Ping: ping <IPv4 address> (one ICMP echo request).\n");
        write_output("Pong: W/S and arrow keys. P or click Pause/Resume.\n");
        write_output("Tetris: arrows, Z/X rotate, Space drops, R restarts.\n");
        write_output("       P or click Pause/Resume. Ctrl+C exits any app.\n");
        if (capture_output != NULL) {
            write_output("Launch interactive apps from the app drawer; they temporarily run in the kernel shell.\n");
        }
    } else if (string_equals(input, "cmds")) {
        write_output("cmds - list commands\n");
        write_output("help - commands, apps, and controls\n");
        write_output("apps - list apps\n");
        write_output("run <app> - run an app\n");
        write_output("ping <IPv4 address> - send one ICMP echo request\n");
        write_output("gui - open the userspace desktop\n");
        write_output("fpscounter on|off - toggle the top-right FPS display\n");
        write_output("clear - clear the terminal\n");
    } else if (string_equals(input, "apps")) {
        write_output("snake - Snake game\n");
        write_output("pong - two-player Pong\n");
        write_output("tetris - falling block game\n");
        write_output("3d - rotating wireframe cube\n");
        write_output("userspace - run the ring-3 GUI app\n");
        write_output("keyboard - keyboard input test\n");
        write_output("editor - temporary text editor\n");
        write_output("fastfetch - show system information\n");
        write_output("particles - particle simulator\n");
        write_output("life - Conway's Game of Life\n");
        write_output("physics - physics sandbox\n");
        write_output("calculator - integer calculator\n");
        write_output("browser - offline HTML viewer (run browser)\n");
        write_output("doom - Doom shareware (requires a DOOM1.WAD boot module)\n");
        write_output("gui - ring-3 desktop with a dock and terminal\n");
    } else if (string_starts_with(input, "fpscounter")) {
        if (string_equals(input, "fpscounter on")) {
            graphics_fpscounter_set_enabled(true);
            write_output("FPS counter enabled.\n");
        } else if (string_equals(input, "fpscounter off")) {
            graphics_fpscounter_set_enabled(false);
            write_output("FPS counter disabled.\n");
        } else if (string_equals(input, "fpscounter")) {
            write_output(graphics_fpscounter_is_enabled()
                             ? "FPS counter is on. Use fpscounter off to disable it.\n"
                             : "FPS counter is off. Use fpscounter on to enable it.\n");
        } else {
            write_output("Usage: fpscounter [on|off]\n");
        }
    } else if (parse_run_app(input, "browser")) {
        if (capture_output != NULL) {
            if (shell_request_gui_app(USER_APP_BROWSER)) {
                write_output("Launching Browser.\n");
            } else {
                write_output("Unable to launch Browser.\n");
            }
        } else {
            render_shell();
            web_browser_run();
            write_output("Browser closed.\n");
        }
    } else if (parse_run_app(input, "doom")) {
        if (capture_output != NULL) {
            if (shell_request_gui_app(USER_APP_DOOM)) {
                write_output("Launching Doom.\n");
            } else {
                write_output("Doom is unavailable; rebuild with a valid DOOM1.WAD.\n");
            }
        } else if (user_mode_doom_available()) {
            render_shell();
            user_mode_run_doom();
            write_output("Doom closed.\n");
        } else {
            write_output("Doom is unavailable; rebuild with a valid DOOM1.WAD.\n");
        }
    } else if (capture_output != NULL &&
               (parse_run_app(input, "snake") ||
                parse_run_app(input, "pong") ||
                parse_run_app(input, "tetris") ||
                parse_run_app(input, "3d") ||
                parse_run_app(input, "userspace") ||
                parse_run_app(input, "keyboard") ||
                parse_run_app(input, "editor") ||
                parse_run_app(input, "fastfetch") ||
                parse_run_app(input, "neofetch") ||
                parse_run_app(input, "particles") ||
                parse_run_app(input, "life") ||
                parse_run_app(input, "physics") ||
                parse_run_app(input, "calculator"))) {
        uint32_t app_id = gui_app_for_command(input);
        if (app_id == UINT32_MAX) {
            write_output("The GUI desktop is already running.\n");
        } else if (shell_request_gui_app(app_id)) {
            write_output("Launching app in the desktop.\n");
        } else {
            write_output("Unable to launch that app from the GUI terminal.\n");
        }
    } else if (parse_run_app(input, "snake")) {
        render_shell();
        snake_run();
        write_output("Snake closed.\n");
    } else if (parse_run_app(input, "pong")) {
        render_shell();
        pong_run();
        write_output("Pong closed.\n");
    } else if (parse_run_app(input, "tetris")) {
        render_shell();
        tetris_run();
        write_output("Tetris closed.\n");
    } else if (parse_run_app(input, "3d")) {
        render_shell();
        demo3d_run();
        write_output("3D demo closed. The cube has returned to flatland.\n");
    } else if (parse_run_app(input, "userspace")) {
        run_gui_session();
        write_output("Userspace GUI closed.\n");
    } else if (parse_run_app(input, "keyboard")) {
        render_shell();
        keyboard_test_run();
        write_output("Keyboard test closed.\n");
    } else if (parse_run_app(input, "editor")) {
        render_shell();
        editor_run();
        write_output("Editor closed. Nothing was saved.\n");
    } else if (parse_run_app(input, "fastfetch") ||
               parse_run_app(input, "neofetch")) {
        render_shell();
        fastfetch_run();
        write_output("Fastfetch closed.\n");
    } else if (parse_run_app(input, "particles")) {
        render_shell();
        particle_simulator_run();
        write_output("Particle simulator closed.\n");
    } else if (parse_run_app(input, "life")) {
        render_shell();
        game_of_life_run();
        write_output("Game of Life closed.\n");
    } else if (parse_run_app(input, "physics")) {
        render_shell();
        physics_sandbox_run();
        write_output("Physics sandbox closed.\n");
    } else if (parse_run_app(input, "calculator")) {
        render_shell();
        calculator_run();
        write_output("Calculator closed.\n");
    } else if (string_equals(input, "gui")) {
        input_length = 0;
        run_gui_session();
        write_output("GUI closed.\n");
    } else if (string_equals(input, "clear")) {
        clear_history();
    } else if (string_equals(input, "ping") || string_starts_with(input, "ping ")) {
        const char *target = input + (input[4] == ' ' ? 5 : 4);
        while (*target == ' ') target++;
        uint32_t address = 0;
        if (*target == '\0') {
            write_output("Usage: ping <IPv4 address or hostname>\n");
        } else if (!parse_ipv4_address(target, &address) &&
                   !network_resolve_ipv4(target, &address)) {
            write_output("Could not resolve host.\n");
        } else if (network_ping_ipv4(address)) {
            write_output("Reply from ");
            write_output(target);
            write_output(": 8 bytes received\n");
        } else {
            write_output("Ping failed or request timed out.\n");
        }
    } else if (input_length != 0) {
        write_output("Unknown command. Type cmds to list commands.\n");
    }
    input_length = 0;
}

size_t shell_execute_user_command(const char *command, char *output,
                                  size_t capacity) {
    if (command == NULL || output == NULL || capacity == 0) {
        return 0;
    }

    size_t command_length = 0;
    while (command[command_length] && command_length + 1 < MAX_INPUT) {
        command_length++;
    }
    if (command[command_length] != '\0') {
        return 0;
    }

    char saved_input[MAX_INPUT];
    for (uint32_t index = 0; index < MAX_INPUT; index++) {
        saved_input[index] = input[index];
    }
    uint32_t saved_input_length = input_length;

    output[0] = '\0';
    capture_output = output;
    capture_capacity = capacity;
    capture_length = 0;

    if (string_equals(command, "clear")) {
        capture_output = NULL;
        capture_capacity = 0;
        capture_length = 0;
        for (uint32_t index = 0; index < MAX_INPUT; index++) {
            input[index] = saved_input[index];
        }
        input_length = saved_input_length;
        return 0;
    }

    if (string_equals(command, "gui")) {
        write_output("The GUI is already running.\n");
    } else {
        for (size_t index = 0; index <= command_length; index++) {
            input[index] = command[index];
        }
        input_length = (uint32_t)command_length;
        execute_command();
    }

    size_t result_length = capture_length;
    capture_output = NULL;
    capture_capacity = 0;
    capture_length = 0;
    for (uint32_t index = 0; index < MAX_INPUT; index++) {
        input[index] = saved_input[index];
    }
    input_length = saved_input_length;
    return result_length;
}

void shell_run(void) {
    uint32_t framebuffer_columns = (uint32_t)(width / 8);
    uint32_t framebuffer_rows = (uint32_t)(height / 16);
    columns = framebuffer_columns < MAX_COLUMNS ? framebuffer_columns : MAX_COLUMNS;
    rows = framebuffer_rows < MAX_ROWS ? framebuffer_rows : MAX_ROWS;
    if (columns > MAX_INPUT + 2) {
        columns = MAX_INPUT + 2;
    }
    if (columns < 3 || rows < 2) {
        return;
    }

    clear_history();
    write_output("tung tung larp OS terminal\n");
    write_output("Type cmds for commands, apps for applications, or gui for the desktop.\n");
    render_shell();

    int32_t mouse_x = (int32_t)width / 2;
    int32_t mouse_y = (int32_t)height / 2;
    mouse_cursor_draw((uint32_t)mouse_x, (uint32_t)mouse_y);

    for (;;) {
        bool cursor_hidden = false;
        struct mouse_event pointer_event;
        while (mouse_read_event(&pointer_event)) {
            if (!cursor_hidden) {
                mouse_cursor_erase();
                cursor_hidden = true;
            }
            mouse_x += pointer_event.dx;
            mouse_y -= pointer_event.dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if ((uint64_t)mouse_x >= width) mouse_x = (int32_t)width - 1;
            if ((uint64_t)mouse_y >= height) mouse_y = (int32_t)height - 1;
        }

        struct keyboard_event event;
        if (keyboard_read_event(&event)) {
            keyboard_take_app_exit();
            if (event.pressed && !event.extended) {
                if (event.character == '\n') {
                    if (!cursor_hidden) {
                        mouse_cursor_erase();
                        cursor_hidden = true;
                    }
                    execute_command();
                    render_shell();
                } else if (event.character == '\b' && input_length != 0) {
                    if (!cursor_hidden) {
                        mouse_cursor_erase();
                        cursor_hidden = true;
                    }
                    input_length--;
                    input[input_length] = '\0';
                    render_prompt_input();
                } else if (event.character >= 32 &&
                           event.character <= 126 &&
                           input_length + 1 < MAX_INPUT &&
                           input_length + 3 < columns) {
                    if (!cursor_hidden) {
                        mouse_cursor_erase();
                        cursor_hidden = true;
                    }
                    input[input_length++] = event.character;
                    input[input_length] = '\0';
                    render_prompt_input();
                }
            }
        }
        if (cursor_hidden) {
            mouse_cursor_draw((uint32_t)mouse_x, (uint32_t)mouse_y);
        }
        __asm__ volatile("pause");
    }
}
