#include <stdint.h>

#include "doom_user_api.h"
#include "doomgeneric.h"
#include "doomkeys.h"
#include "i_system.h"
#include "user_syscall.h"

uint64_t doom_syscall6(uint64_t number, uint64_t arg1, uint64_t arg2,
                       uint64_t arg3, uint64_t arg4, uint64_t arg5,
                       uint64_t arg6, uint64_t *result_rdx) {
    register uint64_t rax __asm__("rax") = number;
    register uint64_t rdi __asm__("rdi") = arg1;
    register uint64_t rsi __asm__("rsi") = arg2;
    register uint64_t rdx __asm__("rdx") = arg3;
    register uint64_t rcx __asm__("rcx") = arg4;
    register uint64_t r8 __asm__("r8") = arg5;
    register uint64_t r9 __asm__("r9") = arg6;
    __asm__ volatile("int $0x80"
                     : "+a"(rax), "+d"(rdx)
                     : "D"(rdi), "S"(rsi), "c"(rcx), "r"(r8), "r"(r9)
                     : "memory", "cc");
    if (result_rdx != 0) {
        *result_rdx = rdx;
    }
    return rax;
}

const uint8_t *doom_wad_data(size_t *size) {
    uint64_t wad_size = 0;
    uint64_t address =
        doom_syscall6(USER_SYSCALL_GET_WAD, 0, 0, 0, 0, 0, 0, &wad_size);
    if (address == UINT64_MAX || wad_size > SIZE_MAX) {
        return 0;
    }
    *size = (size_t)wad_size;
    return (const uint8_t *)address;
}

int doom_get_mouse_event(int *buttons, int *dx, int *dy) {
    uint64_t event =
        doom_syscall6(USER_SYSCALL_MOUSE_EVENT, 0, 0, 0, 0, 0, 0, 0);
    if ((event & USER_EVENT_AVAILABLE) == 0) {
        return 0;
    }
    *buttons = (int)((event >> 16) & 0xFF);
    *dx = (int)(int8_t)(event & 0xFF);
    *dy = (int)(int8_t)((event >> 8) & 0xFF);
    return 1;
}

static unsigned char doom_key_from_scancode(uint32_t scancode, int extended,
                                            unsigned char character) {
    if (extended) {
        switch (scancode) {
            case 0x1D:
                return KEY_RCTRL;
            case 0x38:
                return KEY_RALT;
            case 0x47:
                return KEY_HOME;
            case 0x48:
                return KEY_UPARROW;
            case 0x49:
                return KEY_PGUP;
            case 0x4B:
                return KEY_LEFTARROW;
            case 0x4D:
                return KEY_RIGHTARROW;
            case 0x4F:
                return KEY_END;
            case 0x50:
                return KEY_DOWNARROW;
            case 0x51:
                return KEY_PGDN;
            case 0x52:
                return KEY_INS;
            case 0x53:
                return KEY_DEL;
            default:
                return character;
        }
    }

    switch (scancode) {
        case 0x01: return KEY_ESCAPE;
        case 0x02: return '1';
        case 0x03: return '2';
        case 0x04: return '3';
        case 0x05: return '4';
        case 0x06: return '5';
        case 0x07: return '6';
        case 0x08: return '7';
        case 0x09: return '8';
        case 0x0A: return '9';
        case 0x0B: return '0';
        case 0x0C: return KEY_MINUS;
        case 0x0D: return KEY_EQUALS;
        case 0x0E: return KEY_BACKSPACE;
        case 0x0F: return KEY_TAB;
        case 0x10: return 'q';
        case 0x11: return 'w';
        case 0x12: return 'e';
        case 0x13: return 'r';
        case 0x14: return 't';
        case 0x15: return 'y';
        case 0x16: return 'u';
        case 0x17: return 'i';
        case 0x18: return 'o';
        case 0x19: return 'p';
        case 0x1A: return '[';
        case 0x1B: return ']';
        case 0x1C: return KEY_ENTER;
        case 0x1D: return KEY_RCTRL;
        case 0x1E: return 'a';
        case 0x1F: return 's';
        case 0x20: return 'd';
        case 0x21: return 'f';
        case 0x22: return 'g';
        case 0x23: return 'h';
        case 0x24: return 'j';
        case 0x25: return 'k';
        case 0x26: return 'l';
        case 0x27: return ';';
        case 0x28: return '\'';
        case 0x29: return '`';
        case 0x2A:
        case 0x36: return KEY_RSHIFT;
        case 0x2B: return '\\';
        case 0x2C: return 'z';
        case 0x2D: return 'x';
        case 0x2E: return 'c';
        case 0x2F: return 'v';
        case 0x30: return 'b';
        case 0x31: return 'n';
        case 0x32: return 'm';
        case 0x33: return ',';
        case 0x34: return '.';
        case 0x35: return '/';
        case 0x38: return KEY_LALT;
        case 0x39: return ' ';
        case 0x3A: return KEY_CAPSLOCK;
        case 0x3B: return KEY_F1;
        case 0x3C: return KEY_F2;
        case 0x3D: return KEY_F3;
        case 0x3E: return KEY_F4;
        case 0x3F: return KEY_F5;
        case 0x40: return KEY_F6;
        case 0x41: return KEY_F7;
        case 0x42: return KEY_F8;
        case 0x43: return KEY_F9;
        case 0x44: return KEY_F10;
        case 0x45: return KEY_NUMLOCK;
        case 0x57: return KEY_F11;
        case 0x58: return KEY_F12;
        default: return character;
    }
}

void DG_Init(void) {
    if (DG_ScreenBuffer == 0) {
        I_Error("Doom could not allocate its frame buffer");
    }
    (void)doom_syscall6(USER_SYSCALL_CURSOR_HIDE, 0, 0, 0, 0, 0, 0, 0);
}

void DG_DrawFrame(void) {
    uint64_t result = doom_syscall6(
        USER_SYSCALL_BLIT, (uint64_t)DG_ScreenBuffer, DOOMGENERIC_RESX,
        DOOMGENERIC_RESY, 0, 0, 0, 0);
    if (result == UINT64_MAX) {
        I_Error("Doom frame buffer blit failed");
    }
}

void DG_SleepMs(uint32_t milliseconds) {
    if (milliseconds > 60000) {
        milliseconds = 60000;
    }
    if (doom_syscall6(USER_SYSCALL_SLEEP, milliseconds, 0, 0, 0, 0, 0, 0) ==
        UINT64_MAX) {
        I_Error("Doom sleep syscall failed");
    }
}

uint32_t DG_GetTicksMs(void) {
    uint64_t ticks =
        doom_syscall6(USER_SYSCALL_GET_TIME, 0, 0, 0, 0, 0, 0, 0);
    if (ticks == UINT64_MAX) {
        I_Error("Doom time syscall failed");
    }
    return (uint32_t)ticks;
}

int DG_GetKey(int *pressed, unsigned char *key) {
    uint64_t event =
        doom_syscall6(USER_SYSCALL_KEY_EVENT, 0, 0, 0, 0, 0, 0, 0);
    if ((event & USER_EVENT_AVAILABLE) == 0) {
        return 0;
    }
    *pressed = (event & USER_KEY_PRESSED) != 0;
    uint32_t scancode =
        (uint32_t)(event >> USER_KEY_SCANCODE_SHIFT) & 0xFF;
    int extended = (event & USER_KEY_EXTENDED) != 0;
    unsigned char character = (unsigned char)((event >> 16) & 0xFF);
    *key = doom_key_from_scancode(scancode, extended, character);
    return *key != 0;
}

void DG_SetWindowTitle(const char *title) {
    (void)title;
}
