#include "fun_apps.h"
#include "../graphics/graphics.h"
#include "../keyboard/keyboard.h"
#include "../rust/network.h"
#include "../rust/rtl8139.h"
#include "../terminal/terminal.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BROWSER_BACKGROUND 0x101A28
#define BROWSER_PANEL 0x1C2A3A
#define BROWSER_TEXT 0xFFFFFF
#define BROWSER_ACCENT 0x7CFC9A
#define ADDRESS_CAPACITY 96
#define PAGE_BUFFER_CAPACITY 16384

static char address[ADDRESS_CAPACITY] = "browser://welcome";
static char page_buffer[PAGE_BUFFER_CAPACITY];
static bool page_loaded;
static bool page_failed;
static const char *page_error = "";
static const char welcome_page[] =
    "<h1>Welcome to ttlOS</h1>"
    "<p>This is a lightweight HTML viewer with TCP/IP and HTTP/1.0.</p>"
    "<p>Enter browser://welcome or an http:// URL (e.g. http://example.com).</p>"
    "<p>Note: HTTPS (TLS) is not supported yet.</p>";

static void draw_text(uint32_t x, uint32_t y, const char *text, uint32_t color) {
    uint32_t columns = (uint32_t)(width / 8);
    for (uint32_t index = 0; text[index] && x + index < columns; index++) {
        put_char(x + index, y, text[index], color, BROWSER_BACKGROUND);
    }
}

static void next_line(uint32_t *x, uint32_t *y) {
    *x = 2;
    (*y)++;
}

static bool starts_with(const char *text, const char *prefix) {
    while (*prefix) {
        if (*text != *prefix) return false;
        text++;
        prefix++;
    }
    return true;
}

static bool tag_matches(const char *tag_start, const char *name) {
    while (*name) {
        char c = *tag_start;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != *name) return false;
        tag_start++;
        name++;
    }
    return *tag_start == '>' || *tag_start == ' ' || *tag_start == '\t' ||
           *tag_start == '/';
}

static char decode_entity(const char **html_ptr) {
    const char *s = *html_ptr;
    if (starts_with(s, "&amp;")) { *html_ptr += 5; return '&'; }
    if (starts_with(s, "&lt;")) { *html_ptr += 4; return '<'; }
    if (starts_with(s, "&gt;")) { *html_ptr += 4; return '>'; }
    if (starts_with(s, "&quot;")) { *html_ptr += 6; return '"'; }
    if (starts_with(s, "&nbsp;")) { *html_ptr += 6; return ' '; }
    *html_ptr += 1;
    return '&';
}

static void render_html(const char *html, uint32_t max_rows) {
    uint32_t columns = (uint32_t)(width / 8);
    uint32_t x = 2;
    uint32_t y = 5;
    bool skip_block = false;
    while (*html && y < max_rows) {
        if (*html == '<') {
            html++;
            bool closing = *html == '/';
            if (closing) html++;
            if (!closing && (tag_matches(html, "script") || tag_matches(html, "style"))) {
                skip_block = true;
            } else if (closing && (tag_matches(html, "script") || tag_matches(html, "style"))) {
                skip_block = false;
            }
            char tag = *html;
            if (tag >= 'A' && tag <= 'Z') tag += 'a' - 'A';
            while (*html && *html != '>') html++;
            if (*html) html++;
            if (!skip_block &&
                (tag == 'h' || tag == 'p' || tag == 'd' || tag == 'l' ||
                 tag == 'b' || tag == 't')) {
                if (x != 2 || closing) next_line(&x, &y);
            }
            continue;
        }
        if (skip_block) {
            html++;
            continue;
        }
        char character = *html == '&' ? decode_entity(&html) : *html++;
        if (character == '\r') continue;
        if (character == ' ' || character == '\n' || character == '\t') {
            if (x > 2 && x < columns) {
                put_char(x++, y, ' ', BROWSER_TEXT, BROWSER_BACKGROUND);
            }
            continue;
        }
        if (x >= columns) next_line(&x, &y);
        if (y < max_rows) {
            put_char(x++, y, character, BROWSER_TEXT, BROWSER_BACKGROUND);
        }
    }
}

static bool is_welcome_address(void) {
    static const char welcome[] = "browser://welcome";
    uint32_t index = 0;
    while (address[index] && address[index] == welcome[index]) index++;
    return address[index] == '\0' && welcome[index] == '\0';
}

static void load_address(void) {
    page_loaded = false;
    page_failed = false;
    page_error = "";
    if (is_welcome_address()) {
        return;
    }
    if (!network_is_ready()) {
        page_failed = true;
        page_error = "No network interface available.";
        return;
    }
    draw_text(2, 6, "Loading...", BROWSER_ACCENT);
    graphics_fpscounter_present();
    size_t length = 0;
    if (network_http_get(address, page_buffer, sizeof(page_buffer) - 1, &length)) {
        page_buffer[length] = '\0';
        page_loaded = true;
    } else {
        page_failed = true;
        page_error = "HTTP request failed (DNS, TCP connect, or timeout).";
    }
}

static void render_browser(void) {
    graphics_fill_rect(0, 0, (uint32_t)width, (uint32_t)height,
                       BROWSER_BACKGROUND);
    graphics_fill_rect(0, 0, (uint32_t)width, 48, BROWSER_PANEL);
    draw_text(2, 0, "ttlOS Browser - TCP/IP + HTTP/1.0", BROWSER_ACCENT);
    draw_text(2, 1, "URL:", BROWSER_TEXT);
    draw_text(7, 1, address, BROWSER_ACCENT);
    draw_text(2, 3, network_is_ready()
                         ? (rtl8139_is_ready()
                                ? "Network: RTL8139 Ethernet (TCP/IP + HTTP ready)"
                                : "Network: USB net (TCP/IP + HTTP ready)")
                         : "Network: no interface detected",
              BROWSER_TEXT);
    draw_text(2, 4, "Enter loads URL (http://... or browser://welcome); Ctrl+C exits.", BROWSER_TEXT);
    if (is_welcome_address()) {
        render_html(welcome_page, (uint32_t)(height / 16) - 1);
    } else if (page_loaded) {
        render_html(page_buffer, (uint32_t)(height / 16) - 1);
    } else if (page_failed) {
        draw_text(2, 6, page_error, BROWSER_TEXT);
        draw_text(2, 7, "Try browser://welcome or http://10.0.2.2/.", BROWSER_TEXT);
    } else {
        draw_text(2, 6, "Press Enter to load this URL.", BROWSER_TEXT);
    }
    graphics_fpscounter_present();
}

void web_browser_run(void) {
    page_loaded = false;
    page_failed = false;
    bool redraw = true;
    for (;;) {
        if (redraw) {
            render_browser();
            redraw = false;
        }
        struct keyboard_event event;
        if (!keyboard_read_event(&event)) {
            __asm__ volatile("pause");
            continue;
        }
        if (keyboard_take_app_exit()) return;
        if (!event.pressed || event.extended) continue;
        if (event.character == '\n') {
            load_address();
            redraw = true;
        } else if (event.character == '\b') {
            uint32_t length = 0;
            while (address[length]) length++;
            if (length != 0) address[length - 1] = '\0';
            redraw = true;
        } else if (event.character >= 32 && event.character <= 126) {
            uint32_t length = 0;
            while (address[length]) length++;
            if (length + 1 < sizeof(address)) {
                address[length] = event.character;
                address[length + 1] = '\0';
                redraw = true;
            }
        }
    }
}
