#include "fun_apps.h"
#include "../devices/tsc/tsc.h"
#include "../graphics/graphics.h"
#include "../keyboard/keyboard.h"
#include "../mouse/mouse.h"
#include "../terminal/terminal.h"
#include "../timer/timer.h"
#include <stdbool.h>
#include <stdint.h>

#define APP_BACKGROUND 0x101A28
#define APP_TEXT 0xFFFFFF
#define APP_ACCENT 0x7CFC9A
#define PARTICLE_LIMIT 128
#define LIFE_COLUMNS 120
#define LIFE_ROWS 70
#define LIFE_CELL_SIZE 8
#define PHYSICS_LIMIT 64
#define CALCULATOR_INPUT 64

struct particle {
    int32_t x;
    int32_t y;
    int32_t vx;
    int32_t vy;
    uint32_t color;
};

struct physics_ball {
    int32_t x;
    int32_t y;
    int32_t vx;
    int32_t vy;
    uint32_t color;
};

static struct particle particles[PARTICLE_LIMIT];
static uint8_t life_current[LIFE_ROWS][LIFE_COLUMNS];
static uint8_t life_next[LIFE_ROWS][LIFE_COLUMNS];
static struct physics_ball physics_balls[PHYSICS_LIMIT];
static uint32_t random_state = 0x2F6E2B1U;

static uint32_t random_next(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void draw_string(uint32_t x, uint32_t y, const char *text,
                        uint32_t color) {
    for (uint32_t index = 0; text[index] != '\0'; index++) {
        put_char(x + index, y, text[index], color, APP_BACKGROUND);
    }
}

static void draw_app_header(const char *title, const char *instructions) {
    graphics_fill_rect(0, 0, (uint32_t)width, (uint32_t)height,
                       APP_BACKGROUND);
    draw_string(2, 1, title, APP_ACCENT);
    draw_string(2, 3, instructions, APP_TEXT);
    draw_string(2, 4, "Ctrl+C returns to the userspace desktop.", APP_TEXT);
}

static bool consume_app_exit(void) {
    return keyboard_take_app_exit();
}

static void initialize_particles(uint32_t count) {
    random_state ^= (uint32_t)rdtsc();
    for (uint32_t index = 0; index < count; index++) {
        particles[index].x = (int32_t)(random_next() % (uint32_t)width);
        particles[index].y =
            64 + (int32_t)(random_next() % ((uint32_t)height > 64
                                                ? (uint32_t)height - 64
                                                : 1));
        particles[index].vx = (int32_t)(random_next() % 7) - 3;
        particles[index].vy = (int32_t)(random_next() % 3);
        particles[index].color =
            0x4080C0U | (random_next() & 0x3F3F3FU);
    }
}

void particle_simulator_run(void) {
    terminal_init(false);
    initialize_particles(PARTICLE_LIMIT / 2);
    uint32_t count = PARTICLE_LIMIT / 2;
    int32_t mouse_x = (int32_t)(width / 2);
    int32_t mouse_y = (int32_t)(height / 2);
    uint64_t ticks_per_frame = tsc_get_freq() / 60;
    if (ticks_per_frame == 0) {
        ticks_per_frame = 1;
    }
    uint64_t next_frame = rdtsc();
    draw_app_header("Particle Simulator",
                    "Particles fall and bounce. Hold the left mouse button to add particles.");

    while (!consume_app_exit()) {
        struct keyboard_event key;
        while (keyboard_read_event(&key)) {
        }
        if (keyboard_take_app_exit()) return;
        struct mouse_event mouse;
        while (mouse_read_event(&mouse)) {
            mouse_x += mouse.dx;
            mouse_y -= mouse.dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if ((uint64_t)mouse_x >= width) mouse_x = (int32_t)width - 1;
            if ((uint64_t)mouse_y >= height) mouse_y = (int32_t)height - 1;
            if ((mouse.buttons & 1) && count < PARTICLE_LIMIT) {
                particles[count++] = (struct particle){
                    mouse_x, mouse_y, (int32_t)(random_next() % 9) - 4,
                    -3 - (int32_t)(random_next() % 6),
                    0x4080C0U | (random_next() & 0x3F3F3FU)};
            }
        }

        if (rdtsc() < next_frame) {
            __asm__ volatile("pause");
            continue;
        }
        next_frame = rdtsc() + ticks_per_frame;
        draw_app_header(
            "Particle Simulator",
            "Particles fall and bounce. Hold the left mouse button to add particles.");
        for (uint32_t index = 0; index < count; index++) {
            struct particle *particle = &particles[index];
            particle->vy += 1;
            particle->x += particle->vx;
            particle->y += particle->vy;
            if (particle->x < 2 || (uint64_t)particle->x + 2 >= width) {
                particle->vx = -particle->vx;
                particle->x += particle->vx * 2;
            }
            if (particle->y < 80 || (uint64_t)particle->y + 3 >= height) {
                particle->vy = -particle->vy / 2;
                particle->y += particle->vy * 2;
            }
            graphics_fill_rect((uint32_t)particle->x,
                               (uint32_t)particle->y, 3, 3, particle->color);
        }
        graphics_fpscounter_present();
    }
}

static void life_randomize(uint32_t columns, uint32_t rows) {
    random_state ^= (uint32_t)rdtsc();
    for (uint32_t row = 0; row < rows; row++) {
        for (uint32_t column = 0; column < columns; column++) {
            life_current[row][column] = (uint8_t)(random_next() & 1);
        }
    }
}
static void life_step(uint32_t columns, uint32_t rows) {
    for (uint32_t row = 0; row < rows; row++) {
        for (uint32_t column = 0; column < columns; column++) {
            uint32_t neighbors = 0;
            for (int32_t dy = -1; dy <= 1; dy++) {
                for (int32_t dx = -1; dx <= 1; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    int32_t x = (int32_t)column + dx;
                    int32_t y = (int32_t)row + dy;
                    if (x >= 0 && y >= 0 && (uint32_t)x < columns &&
                        (uint32_t)y < rows) {
                        neighbors += life_current[y][x] != 0;
                    }
                }
            }
            life_next[row][column] =
                (uint8_t)(neighbors == 3 ||
                          (life_current[row][column] && neighbors == 2));
        }
    }
    for (uint32_t row = 0; row < rows; row++) {
        for (uint32_t column = 0; column < columns; column++) {
            life_current[row][column] = life_next[row][column];
        }
    }
}

static void life_draw(uint32_t columns, uint32_t rows, uint32_t paused) {
    draw_app_header("Conway's Game of Life",
                    paused ? "Paused: Space resumes, N steps, R randomizes, C clears; click cells to edit."
                           : "Running: Space pauses, N steps, R randomizes, C clears; click cells to edit.");
    uint32_t start_x =
        ((uint32_t)width - columns * LIFE_CELL_SIZE) / 2;
    uint32_t start_y = 96;
    for (uint32_t row = 0; row < rows; row++) {
        for (uint32_t column = 0; column < columns; column++) {
            if (life_current[row][column]) {
                graphics_fill_rect(start_x + column * LIFE_CELL_SIZE + 1,
                                   start_y + row * LIFE_CELL_SIZE + 1,
                                   LIFE_CELL_SIZE - 1, LIFE_CELL_SIZE - 1,
                                   APP_ACCENT);
            }
        }
    }
    graphics_fpscounter_present();
}

void game_of_life_run(void) {
    terminal_init(false);
    uint32_t columns = (uint32_t)width / LIFE_CELL_SIZE;
    uint32_t rows = ((uint32_t)height - 96) / LIFE_CELL_SIZE;
    if (columns > LIFE_COLUMNS) columns = LIFE_COLUMNS;
    if (rows > LIFE_ROWS) rows = LIFE_ROWS;
    if (columns == 0 || rows == 0) return;
    life_randomize(columns, rows);
    uint32_t paused = 0;
    int32_t mouse_x = (int32_t)(width / 2);
    int32_t mouse_y = (int32_t)(height / 2);
    uint32_t left_button_down = 0;
    uint64_t next_step = rdtsc() + tsc_get_freq() / 6;

    life_draw(columns, rows, paused);
    while (!consume_app_exit()) {
        uint32_t redraw = 0;
        struct keyboard_event key;
        while (keyboard_read_event(&key)) {
            if (!key.pressed || key.extended) continue;
            if (key.character == ' ') {
                paused = !paused;
                redraw = 1;
            }
            if (key.character == 'r' || key.character == 'R') {
                life_randomize(columns, rows);
                redraw = 1;
            } else if (key.character == 'c' || key.character == 'C') {
                for (uint32_t row = 0; row < rows; row++) {
                    for (uint32_t column = 0; column < columns; column++) {
                        life_current[row][column] = 0;
                    }
                }
                paused = 1;
                redraw = 1;
            } else if ((key.character == 'n' || key.character == 'N') &&
                       paused) {
                life_step(columns, rows);
                redraw = 1;
            }
        }
        if (keyboard_take_app_exit()) return;

        struct mouse_event mouse;
        while (mouse_read_event(&mouse)) {
            mouse_x += mouse.dx;
            mouse_y -= mouse.dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if ((uint64_t)mouse_x >= width) mouse_x = (int32_t)width - 1;
            if ((uint64_t)mouse_y >= height) mouse_y = (int32_t)height - 1;
            uint32_t button_down = mouse.buttons & 1;
            if (button_down && !left_button_down && mouse_y >= 96) {
                int32_t start_x =
                    ((int32_t)width - (int32_t)(columns * LIFE_CELL_SIZE)) / 2;
                int32_t column = (mouse_x - start_x) / LIFE_CELL_SIZE;
                int32_t row = (mouse_y - 96) / LIFE_CELL_SIZE;
                if (column >= 0 && row >= 0 && (uint32_t)column < columns &&
                    (uint32_t)row < rows) {
                    life_current[row][column] ^= 1;
                    redraw = 1;
                }
            }
            left_button_down = button_down;
        }

        if (!paused && rdtsc() >= next_step) {
            life_step(columns, rows);
            next_step = rdtsc() + tsc_get_freq() / 6;
            redraw = 1;
        }
        if (redraw) {
            life_draw(columns, rows, paused);
        }
        sleep(30);
    }
}

static void physics_draw(uint32_t count) {
    draw_app_header("Physics Sandbox",
                    "Click to drop balls. Gravity, walls and floor collisions are active.");
    graphics_fill_rect(0, (uint32_t)height - 24, (uint32_t)width, 4,
                       0xB6A477);
    for (uint32_t index = 0; index < count; index++) {
        graphics_fill_rect((uint32_t)physics_balls[index].x,
                           (uint32_t)physics_balls[index].y, 14, 14,
                           physics_balls[index].color);
    }
    graphics_fpscounter_present();
}

void physics_sandbox_run(void) {
    terminal_init(false);
    uint32_t count = 8;
    int32_t mouse_x = (int32_t)(width / 2);
    int32_t mouse_y = 100;
    random_state ^= (uint32_t)rdtsc();
    for (uint32_t index = 0; index < count; index++) {
        physics_balls[index] = (struct physics_ball){
            (int32_t)(width / 2) + (int32_t)(index * 18),
            80 + (int32_t)(index * 3),
            (int32_t)(random_next() % 5) - 2, 0,
            0x4080C0U | (random_next() & 0x3F3F3FU)};
    }

    while (!consume_app_exit()) {
        struct keyboard_event key;
        while (keyboard_read_event(&key)) {
        }
        if (keyboard_take_app_exit()) return;
        struct mouse_event mouse;
        while (mouse_read_event(&mouse)) {
            mouse_x += mouse.dx;
            mouse_y -= mouse.dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 72) mouse_y = 72;
            if ((uint64_t)mouse_x >= width) mouse_x = (int32_t)width - 1;
            if ((uint64_t)mouse_y >= height) mouse_y = (int32_t)height - 1;
            if ((mouse.buttons & 1) && count < PHYSICS_LIMIT) {
                physics_balls[count++] = (struct physics_ball){
                    mouse_x, mouse_y, (int32_t)(random_next() % 7) - 3, -5,
                    0x4080C0U | (random_next() & 0x3F3F3FU)};
            }
        }

        for (uint32_t index = 0; index < count; index++) {
            struct physics_ball *ball = &physics_balls[index];
            ball->vy += 1;
            ball->x += ball->vx;
            ball->y += ball->vy;
            if (ball->x < 0 || (uint64_t)ball->x + 14 >= width) {
                ball->vx = -ball->vx;
                ball->x += ball->vx * 2;
            }
            if ((uint64_t)ball->y + 14 >= height - 24) {
                ball->y = (int32_t)height - 38;
                ball->vy = -ball->vy * 3 / 4;
            }
            for (uint32_t other = 0; other < index; other++) {
                struct physics_ball *neighbor = &physics_balls[other];
                int32_t dx = ball->x - neighbor->x;
                int32_t dy = ball->y - neighbor->y;
                if (dx > -14 && dx < 14 && dy > -14 && dy < 14) {
                    int32_t velocity = ball->vy;
                    ball->vy = neighbor->vy;
                    neighbor->vy = velocity;
                }
            }
        }
        physics_draw(count);
        sleep(16);
    }
}

struct calculator_parser {
    const char *input;
    uint32_t offset;
    bool failed;
};

static void calculator_skip_spaces(struct calculator_parser *parser) {
    while (parser->input[parser->offset] == ' ') parser->offset++;
}

static int64_t calculator_expression(struct calculator_parser *parser);

static int64_t calculator_number(struct calculator_parser *parser) {
    calculator_skip_spaces(parser);
    if (parser->input[parser->offset] == '(') {
        parser->offset++;
        int64_t result = calculator_expression(parser);
        calculator_skip_spaces(parser);
        if (parser->input[parser->offset] != ')') {
            parser->failed = true;
            return 0;
        }
        parser->offset++;
        return result;
    }
    bool negative = false;
    if (parser->input[parser->offset] == '-') {
        negative = true;
        parser->offset++;
    }
    calculator_skip_spaces(parser);
    if (parser->input[parser->offset] < '0' ||
        parser->input[parser->offset] > '9') {
        parser->failed = true;
        return 0;
    }
    int64_t number = 0;
    while (parser->input[parser->offset] >= '0' &&
           parser->input[parser->offset] <= '9') {
        number = number * 10 + parser->input[parser->offset++] - '0';
    }
    return negative ? -number : number;
}

static int64_t calculator_term(struct calculator_parser *parser) {
    int64_t result = calculator_number(parser);
    while (!parser->failed) {
        calculator_skip_spaces(parser);
        char operation = parser->input[parser->offset];
        if (operation != '*' && operation != '/') break;
        parser->offset++;
        int64_t right = calculator_number(parser);
        if (operation == '*') {
            result *= right;
        } else if (right == 0) {
            parser->failed = true;
        } else {
            result /= right;
        }
    }
    return result;
}

static int64_t calculator_expression(struct calculator_parser *parser) {
    int64_t result = calculator_term(parser);
    while (!parser->failed) {
        calculator_skip_spaces(parser);
        char operation = parser->input[parser->offset];
        if (operation != '+' && operation != '-') break;
        parser->offset++;
        int64_t right = calculator_term(parser);
        result = operation == '+' ? result + right : result - right;
    }
    return result;
}

static void calculator_append_number(char *output, uint32_t *length,
                                     int64_t value) {
    char reversed[24];
    uint32_t count = 0;
    uint64_t magnitude;
    if (value < 0) {
        output[(*length)++] = '-';
        magnitude = (uint64_t)(-(value + 1)) + 1;
    } else {
        magnitude = (uint64_t)value;
    }
    do {
        reversed[count++] = (char)('0' + magnitude % 10);
        magnitude /= 10;
    } while (magnitude != 0);
    while (count != 0) output[(*length)++] = reversed[--count];
    output[*length] = '\0';
}

static void calculator_draw(const char *expression, uint32_t length,
                            const char *result, uint32_t result_length,
                            bool has_result) {
    graphics_fill_rect(0, 0, (uint32_t)width, (uint32_t)height,
                       APP_BACKGROUND);
    draw_string(2, 1, "Calculator", APP_ACCENT);
    draw_string(2, 3, "Type an integer expression. Enter evaluates; C clears.",
                APP_TEXT);
    draw_string(2, 4, "Supports +, -, *, /, parentheses and unary minus.",
                APP_TEXT);
    graphics_fill_rect(48, 112, (uint32_t)width - 96, 80, 0x1C2A3A);
    for (uint32_t index = 0; index < length; index++) {
        put_char(8 + index, 8, expression[index], APP_TEXT, 0x1C2A3A);
    }
    if (has_result) {
        for (uint32_t index = 0; index < result_length; index++) {
            put_char(8 + index, 11, result[index], APP_ACCENT,
                     APP_BACKGROUND);
        }
    }
    draw_string(2, 13, "Ctrl+C returns to the desktop.", APP_TEXT);
    graphics_fpscounter_present();
}

void calculator_run(void) {
    terminal_init(false);
    char expression[CALCULATOR_INPUT] = {0};
    char result[32] = {0};
    uint32_t length = 0;
    uint32_t result_length = 0;
    bool has_result = false;
    calculator_draw(expression, length, result, result_length, has_result);
    while (!consume_app_exit()) {
        bool redraw = false;
        struct keyboard_event event;
        while (keyboard_read_event(&event)) {
            if (!event.pressed || event.extended) continue;
            if (event.character == '\b' && length != 0) {
                expression[--length] = '\0';
                has_result = false;
                redraw = true;
            } else if (event.character == '\n' && length != 0) {
                struct calculator_parser parser = {expression, 0, false};
                int64_t value = calculator_expression(&parser);
                calculator_skip_spaces(&parser);
                if (parser.failed || expression[parser.offset] != '\0') {
                    const char error[] = "Invalid expression";
                    for (result_length = 0;
                         result_length < sizeof(error); result_length++) {
                        result[result_length] = error[result_length];
                    }
                    result_length = sizeof(error) - 1;
                } else {
                    result_length = 0;
                    result[0] = '\0';
                    calculator_append_number(result, &result_length, value);
                }
                has_result = true;
                redraw = true;
            } else if (event.character == 'c' || event.character == 'C') {
                length = 0;
                expression[0] = '\0';
                has_result = false;
                redraw = true;
            } else if (((event.character >= '0' && event.character <= '9') ||
                        event.character == '+' || event.character == '-' ||
                        event.character == '*' || event.character == '/' ||
                        event.character == '(' || event.character == ')' ||
                        event.character == ' ') &&
                       length + 1 < CALCULATOR_INPUT) {
                expression[length++] = event.character;
                expression[length] = '\0';
                has_result = false;
                redraw = true;
            }
        }
        if (keyboard_take_app_exit()) return;
        if (redraw) {
            calculator_draw(expression, length, result, result_length,
                            has_result);
        }
        __asm__ volatile("pause");
    }
}
