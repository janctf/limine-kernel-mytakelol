#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "doom_user_api.h"
#include "user_syscall.h"

int errno;

struct doom_file {
    const uint8_t *data;
    size_t length;
    size_t position;
    unsigned int kind;
    int active;
};

typedef struct allocation_header {
    size_t size;
    uint64_t guard;
    struct allocation_header *next;
    int is_free;
} allocation_header_t;

static struct doom_file stdin_object = {0, 0, 0, 1, 1};
static struct doom_file stdout_object = {0, 0, 0, 2, 1};
static struct doom_file stderr_object = {0, 0, 0, 3, 1};
static struct doom_file file_slots[4];

FILE *stdin = &stdin_object;
FILE *stdout = &stdout_object;
FILE *stderr = &stderr_object;

static uint8_t *heap_base;
static size_t heap_position;
static size_t heap_capacity;
static allocation_header_t *heap_blocks;
static uint32_t random_state = 0x6D2B79F5U;

#define DOOM_HEAP_CAPACITY (24U * 1024U * 1024U)
#define DOOM_ALLOC_GUARD UINT64_C(0x444F4F4D48454150)

static int write_console(const char *text, size_t length) {
    size_t written = 0;
    while (written < length) {
        size_t chunk = length - written;
        if (chunk > 256) {
            chunk = 256;
        }
        uint64_t result = doom_syscall6(
            USER_SYSCALL_WRITE, (uint64_t)(text + written), chunk, 0, 0, 0,
            0, 0);
        if (result == UINT64_MAX || result == 0) {
            errno = EIO;
            return -1;
        }
        written += (size_t)result;
    }
    return written > INT_MAX ? INT_MAX : (int)written;
}

static void *allocate_from_arena(size_t size) {
    if (size == 0) {
        size = 1;
    }
    if (size > SIZE_MAX - 15) {
        errno = ENOMEM;
        return 0;
    }
    size = (size + 15) & ~(size_t)15;
    if (size > SIZE_MAX - sizeof(allocation_header_t)) {
        errno = ENOMEM;
        return 0;
    }
    size_t required = size + sizeof(allocation_header_t);

    if (heap_base == 0) {
        uint64_t base = doom_syscall6(USER_SYSCALL_MEMORY_ALLOCATE,
                                     DOOM_HEAP_CAPACITY, 0, 0, 0, 0, 0, 0);
        if (base == UINT64_MAX || base == 0) {
            errno = ENOMEM;
            return 0;
        }
        heap_base = (uint8_t *)base;
        heap_capacity = DOOM_HEAP_CAPACITY;
    }

    for (allocation_header_t *header = heap_blocks; header != 0;
         header = header->next) {
        if (!header->is_free || header->size < size) {
            continue;
        }
        if (header->size >= size + sizeof(allocation_header_t) + 16) {
            allocation_header_t *remainder =
                (allocation_header_t *)((uint8_t *)(header + 1) + size);
            remainder->size =
                header->size - size - sizeof(allocation_header_t);
            remainder->guard = DOOM_ALLOC_GUARD;
            remainder->next = header->next;
            remainder->is_free = 1;
            header->next = remainder;
            header->size = size;
        }
        header->is_free = 0;
        return (void *)(header + 1);
    }

    if (required > heap_capacity - heap_position) {
        errno = ENOMEM;
        return 0;
    }
    allocation_header_t *header =
        (allocation_header_t *)(heap_base + heap_position);
    header->size = size;
    header->guard = DOOM_ALLOC_GUARD;
    header->next = 0;
    header->is_free = 0;
    if (heap_blocks == 0) {
        heap_blocks = header;
    } else {
        allocation_header_t *last = heap_blocks;
        while (last->next != 0) {
            last = last->next;
        }
        last->next = header;
    }
    heap_position += required;
    return (void *)(header + 1);
}

void *malloc(size_t size) {
    return allocate_from_arena(size);
}

void *calloc(size_t count, size_t size) {
    if (size != 0 && count > SIZE_MAX / size) {
        errno = ENOMEM;
        return 0;
    }
    size_t total = count * size;
    void *result = malloc(total);
    if (result != 0) {
        memset(result, 0, total);
    }
    return result;
}

void *realloc(void *pointer, size_t size) {
    if (pointer == 0) {
        return malloc(size);
    }
    if (size == 0) {
        return 0;
    }
    allocation_header_t *old_header =
        ((allocation_header_t *)pointer) - 1;
    if (old_header->guard != DOOM_ALLOC_GUARD || old_header->is_free) {
        errno = EINVAL;
        return 0;
    }
    if (size <= old_header->size) {
        return pointer;
    }
    void *replacement = malloc(size);
    if (replacement != 0) {
        memcpy(replacement, pointer, old_header->size);
    }
    return replacement;
}

void free(void *pointer) {
    if (pointer == 0) {
        return;
    }
    allocation_header_t *target = ((allocation_header_t *)pointer) - 1;
    if (target->guard != DOOM_ALLOC_GUARD || target->is_free) {
        return;
    }
    target->is_free = 1;
    allocation_header_t *previous = 0;
    for (allocation_header_t *block = heap_blocks; block != 0;
         block = block->next) {
        if (block == target) {
            while (block->next != 0 && block->next->is_free) {
                block->size += sizeof(allocation_header_t) + block->next->size;
                block->next = block->next->next;
            }
            if (previous != 0 && previous->is_free) {
                previous->size += sizeof(allocation_header_t) + block->size;
                previous->next = block->next;
            }
            return;
        }
        previous = block;
    }
}

void *memcpy(void *destination, const void *source, size_t length) {
    unsigned char *out = (unsigned char *)destination;
    const unsigned char *in = (const unsigned char *)source;
    for (size_t i = 0; i < length; ++i) {
        out[i] = in[i];
    }
    return destination;
}

void *memmove(void *destination, const void *source, size_t length) {
    unsigned char *out = (unsigned char *)destination;
    const unsigned char *in = (const unsigned char *)source;
    if (out < in) {
        for (size_t i = 0; i < length; ++i) {
            out[i] = in[i];
        }
    } else if (out > in) {
        for (size_t i = length; i != 0; --i) {
            out[i - 1] = in[i - 1];
        }
    }
    return destination;
}

void *memset(void *destination, int value, size_t length) {
    unsigned char *out = (unsigned char *)destination;
    for (size_t i = 0; i < length; ++i) {
        out[i] = (unsigned char)value;
    }
    return destination;
}

int memcmp(const void *left, const void *right, size_t length) {
    const unsigned char *a = (const unsigned char *)left;
    const unsigned char *b = (const unsigned char *)right;
    for (size_t i = 0; i < length; ++i) {
        if (a[i] != b[i]) {
            return a[i] < b[i] ? -1 : 1;
        }
    }
    return 0;
}

size_t strlen(const char *text) {
    size_t length = 0;
    while (text[length] != '\0') {
        ++length;
    }
    return length;
}

size_t strnlen(const char *text, size_t limit) {
    size_t length = 0;
    while (length < limit && text[length] != '\0') {
        ++length;
    }
    return length;
}

int strcmp(const char *left, const char *right) {
    while (*left != '\0' && *left == *right) {
        ++left;
        ++right;
    }
    return (unsigned char)*left - (unsigned char)*right;
}

int strncmp(const char *left, const char *right, size_t limit) {
    for (size_t i = 0; i < limit; ++i) {
        unsigned char a = (unsigned char)left[i];
        unsigned char b = (unsigned char)right[i];
        if (a != b || a == '\0') {
            return a - b;
        }
    }
    return 0;
}

char *strcpy(char *destination, const char *source) {
    char *result = destination;
    while ((*destination++ = *source++) != '\0') {
    }
    return result;
}

char *strncpy(char *destination, const char *source, size_t limit) {
    size_t i = 0;
    for (; i < limit && source[i] != '\0'; ++i) {
        destination[i] = source[i];
    }
    for (; i < limit; ++i) {
        destination[i] = '\0';
    }
    return destination;
}

char *strcat(char *destination, const char *source) {
    strcpy(destination + strlen(destination), source);
    return destination;
}

char *strchr(const char *text, int character) {
    char target = (char)character;
    do {
        if (*text == target) {
            return (char *)text;
        }
    } while (*text++ != '\0');
    return 0;
}

char *strrchr(const char *text, int character) {
    const char *found = 0;
    char target = (char)character;
    do {
        if (*text == target) {
            found = text;
        }
    } while (*text++ != '\0');
    return (char *)found;
}

char *strstr(const char *text, const char *search) {
    if (*search == '\0') {
        return (char *)text;
    }
    size_t search_length = strlen(search);
    for (; *text != '\0'; ++text) {
        if (*text == *search && strncmp(text, search, search_length) == 0) {
            return (char *)text;
        }
    }
    return 0;
}

char *strdup(const char *text) {
    size_t length = strlen(text);
    if (length == SIZE_MAX) {
        errno = ENOMEM;
        return 0;
    }
    char *copy = (char *)malloc(length + 1);
    if (copy != 0) {
        memcpy(copy, text, length + 1);
    }
    return copy;
}

int isdigit(int character) {
    return character >= '0' && character <= '9';
}

int isalpha(int character) {
    return (character >= 'a' && character <= 'z') ||
           (character >= 'A' && character <= 'Z');
}

int isalnum(int character) {
    return isalpha(character) || isdigit(character);
}

int isspace(int character) {
    return character == ' ' || character == '\t' || character == '\n' ||
           character == '\r' || character == '\f' || character == '\v';
}

int isprint(int character) {
    return character >= 0x20 && character <= 0x7E;
}

int tolower(int character) {
    if (character >= 'A' && character <= 'Z') {
        return character + ('a' - 'A');
    }
    return character;
}

int toupper(int character) {
    if (character >= 'a' && character <= 'z') {
        return character - ('a' - 'A');
    }
    return character;
}

int strcasecmp(const char *left, const char *right) {
    while (*left != '\0' && tolower((unsigned char)*left) ==
                                tolower((unsigned char)*right)) {
        ++left;
        ++right;
    }
    return tolower((unsigned char)*left) - tolower((unsigned char)*right);
}

int strncasecmp(const char *left, const char *right, size_t limit) {
    for (size_t i = 0; i < limit; ++i) {
        int a = tolower((unsigned char)left[i]);
        int b = tolower((unsigned char)right[i]);
        if (a != b || a == '\0') {
            return a - b;
        }
    }
    return 0;
}

static int digit_value(int character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'z') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'Z') {
        return character - 'A' + 10;
    }
    return -1;
}

static unsigned long long parse_unsigned(const char *text, char **end,
                                         int base, int *negative_out) {
    const char *cursor = text;
    while (isspace((unsigned char)*cursor)) {
        ++cursor;
    }
    int negative = 0;
    if (*cursor == '+' || *cursor == '-') {
        negative = *cursor == '-';
        ++cursor;
    }
    if (base == 0) {
        if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X')) {
            base = 16;
            cursor += 2;
        } else if (cursor[0] == '0') {
            base = 8;
        } else {
            base = 10;
        }
    } else if (base == 16 && cursor[0] == '0' &&
               (cursor[1] == 'x' || cursor[1] == 'X')) {
        cursor += 2;
    }

    const char *digits_start = cursor;
    unsigned long long value = 0;
    for (;;) {
        int digit = digit_value((unsigned char)*cursor);
        if (digit < 0 || digit >= base) {
            break;
        }
        if (value <= (ULLONG_MAX - (unsigned int)digit) / (unsigned int)base) {
            value = value * (unsigned int)base + (unsigned int)digit;
        } else {
            value = ULLONG_MAX;
        }
        ++cursor;
    }
    if (cursor == digits_start) {
        if (end != 0) {
            *end = (char *)text;
        }
        return 0;
    }
    if (end != 0) {
        *end = (char *)cursor;
    }
    if (negative_out != 0) {
        *negative_out = negative;
    }
    return value;
}

long strtol(const char *text, char **end, int base) {
    int negative = 0;
    unsigned long long value = parse_unsigned(text, end, base, &negative);
    if (negative) {
        if (value > (unsigned long long)LONG_MAX + 1) {
            return LONG_MIN;
        }
        if (value == (unsigned long long)LONG_MAX + 1) {
            return LONG_MIN;
        }
        return -(long)value;
    }
    return value > (unsigned long long)LONG_MAX ? LONG_MAX : (long)value;
}

unsigned long strtoul(const char *text, char **end, int base) {
    int negative = 0;
    unsigned long long value = parse_unsigned(text, end, base, &negative);
    unsigned long result =
        value > (unsigned long)ULONG_MAX ? ULONG_MAX : (unsigned long)value;
    return negative ? (unsigned long)(0UL - result) : result;
}

int atoi(const char *text) {
    return (int)strtol(text, 0, 10);
}

double strtod(const char *text, char **end) {
    const char *cursor = text;
    while (isspace((unsigned char)*cursor)) {
        ++cursor;
    }
    int negative = 0;
    if (*cursor == '+' || *cursor == '-') {
        negative = *cursor == '-';
        ++cursor;
    }
    double value = 0.0;
    int digits = 0;
    while (isdigit((unsigned char)*cursor)) {
        value = value * 10.0 + (*cursor++ - '0');
        ++digits;
    }
    if (*cursor == '.') {
        ++cursor;
        double place = 0.1;
        while (isdigit((unsigned char)*cursor)) {
            value += (*cursor++ - '0') * place;
            place *= 0.1;
            ++digits;
        }
    }
    if (digits == 0) {
        if (end != 0) {
            *end = (char *)text;
        }
        return 0.0;
    }
    if (*cursor == 'e' || *cursor == 'E') {
        const char *exponent_start = cursor++;
        int exponent_negative = 0;
        if (*cursor == '+' || *cursor == '-') {
            exponent_negative = *cursor == '-';
            ++cursor;
        }
        if (!isdigit((unsigned char)*cursor)) {
            cursor = exponent_start;
        } else {
            int exponent = 0;
            while (isdigit((unsigned char)*cursor)) {
                if (exponent < 400) {
                    exponent = exponent * 10 + (*cursor - '0');
                    if (exponent > 400) {
                        exponent = 400;
                    }
                }
                ++cursor;
            }
            double scale = 1.0;
            while (exponent-- > 0) {
                scale *= 10.0;
            }
            value = exponent_negative ? value / scale : value * scale;
        }
    }
    if (end != 0) {
        *end = (char *)cursor;
    }
    return negative ? -value : value;
}

double atof(const char *text) {
    return strtod(text, 0);
}

int abs(int value) {
    return value < 0 ? -value : value;
}

double fabs(double value) {
    return value < 0.0 ? -value : value;
}

static int stream_is_console(FILE *stream) {
    return stream == stdout || stream == stderr;
}

static const uint8_t *get_iwad(size_t *size) {
    static const uint8_t *wad_data;
    static size_t wad_size;
    if (wad_data == 0) {
        wad_data = doom_wad_data(&wad_size);
    }
    if (wad_data == 0) {
        errno = ENOENT;
        return 0;
    }
    *size = wad_size;
    return wad_data;
}

FILE *fopen(const char *path, const char *mode) {
    if (path == 0 || mode == 0) {
        errno = EINVAL;
        return 0;
    }
    if (strchr(mode, 'w') != 0 || strchr(mode, 'a') != 0 ||
        strchr(mode, '+') != 0) {
        errno = EROFS;
        return 0;
    }
    const char *filename = strrchr(path, '/');
    filename = filename == 0 ? path : filename + 1;
    if (strcasecmp(filename, "doom1.wad") != 0) {
        errno = ENOENT;
        return 0;
    }
    size_t wad_size = 0;
    const uint8_t *wad_data = get_iwad(&wad_size);
    if (wad_data == 0) {
        return 0;
    }
    for (size_t i = 0; i < sizeof(file_slots) / sizeof(file_slots[0]); ++i) {
        if (!file_slots[i].active) {
            file_slots[i].data = wad_data;
            file_slots[i].length = wad_size;
            file_slots[i].position = 0;
            file_slots[i].kind = 0;
            file_slots[i].active = 1;
            return &file_slots[i];
        }
    }
    errno = ENOMEM;
    return 0;
}

int fclose(FILE *stream) {
    if (stream == 0) {
        errno = EINVAL;
        return EOF;
    }
    if (stream->kind == 0) {
        stream->active = 0;
        stream->data = 0;
        stream->length = 0;
        stream->position = 0;
    }
    return 0;
}

size_t fread(void *buffer, size_t size, size_t count, FILE *stream) {
    if (buffer == 0 || stream == 0 || size == 0 || count == 0 ||
        stream->kind != 0 || !stream->active) {
        return 0;
    }
    if (count > SIZE_MAX / size) {
        errno = EINVAL;
        return 0;
    }
    size_t requested = size * count;
    size_t available = stream->position <= stream->length
                           ? stream->length - stream->position
                           : 0;
    size_t copied = requested < available ? requested : available;
    memcpy(buffer, stream->data + stream->position, copied);
    stream->position += copied;
    return copied / size;
}

size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream) {
    if (buffer == 0 || stream == 0 || size == 0 || count == 0) {
        return 0;
    }
    if (count > SIZE_MAX / size) {
        errno = EINVAL;
        return 0;
    }
    size_t length = size * count;
    if (stream_is_console(stream)) {
        int result = write_console((const char *)buffer, length);
        return result < 0 ? 0 : (size_t)result / size;
    }
    errno = EROFS;
    return 0;
}

int fseek(FILE *stream, long offset, int origin) {
    if (stream == 0 || stream->kind != 0 || !stream->active) {
        errno = EINVAL;
        return -1;
    }
    size_t base;
    if (origin == SEEK_SET) {
        base = 0;
    } else if (origin == SEEK_CUR) {
        base = stream->position;
    } else if (origin == SEEK_END) {
        base = stream->length;
    } else {
        errno = EINVAL;
        return -1;
    }
    if (offset < 0) {
        unsigned long magnitude = (unsigned long)(-(offset + 1)) + 1;
        if (magnitude > base) {
            errno = EINVAL;
            return -1;
        }
        stream->position = base - magnitude;
    } else {
        if ((unsigned long)offset > stream->length - base) {
            errno = EINVAL;
            return -1;
        }
        stream->position = base + (size_t)offset;
    }
    return 0;
}

long ftell(FILE *stream) {
    if (stream == 0 || stream->kind != 0 || !stream->active ||
        stream->position > LONG_MAX) {
        errno = EINVAL;
        return -1;
    }
    return (long)stream->position;
}

int remove(const char *path) {
    (void)path;
    errno = EROFS;
    return -1;
}

int rename(const char *old_path, const char *new_path) {
    (void)old_path;
    (void)new_path;
    errno = EROFS;
    return -1;
}

int mkdir(const char *path, unsigned int mode) {
    (void)path;
    (void)mode;
    errno = EROFS;
    return -1;
}

int fileno(FILE *stream) {
    if (stream == stdin) {
        return 0;
    }
    if (stream == stdout) {
        return 1;
    }
    if (stream == stderr) {
        return 2;
    }
    errno = EINVAL;
    return -1;
}

int isatty(int file_descriptor) {
    return file_descriptor >= 0 && file_descriptor <= 2;
}

char *getenv(const char *name) {
    (void)name;
    return 0;
}

int system(const char *command) {
    (void)command;
    errno = EROFS;
    return -1;
}

void srand(unsigned int seed) {
    random_state = seed == 0 ? 1 : seed;
}

int rand(void) {
    uint32_t value = random_state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    random_state = value;
    return (int)(value & 0x7FFFFFFFU);
}

__attribute__((noreturn))
void exit(int status) {
    (void)doom_syscall6(USER_SYSCALL_EXIT, (uint64_t)status, 0, 0, 0, 0, 0, 0);
    for (;;) {
        __asm__ volatile("pause");
    }
}

__attribute__((noreturn))
void abort(void) {
    exit(1);
}

typedef struct {
    char *buffer;
    size_t capacity;
    size_t length;
} output_writer_t;

static void writer_char(output_writer_t *writer, char character) {
    if (writer->capacity != 0 && writer->buffer != 0 &&
        writer->length < writer->capacity - 1) {
        writer->buffer[writer->length] = character;
    }
    if (writer->length < SIZE_MAX) {
        ++writer->length;
    }
}

static void writer_text(output_writer_t *writer, const char *text,
                        size_t length) {
    for (size_t i = 0; i < length; ++i) {
        writer_char(writer, text[i]);
    }
}

static size_t unsigned_to_text(unsigned long long value, unsigned int base,
                               int uppercase, char *buffer) {
    const char *digits = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
    char reversed[32];
    size_t length = 0;
    do {
        reversed[length++] = digits[value % base];
        value /= base;
    } while (value != 0);
    for (size_t i = 0; i < length; ++i) {
        buffer[i] = reversed[length - i - 1];
    }
    return length;
}

static void writer_padding(output_writer_t *writer, char character,
                           int count) {
    while (count-- > 0) {
        writer_char(writer, character);
    }
}

static void write_integer(output_writer_t *writer,
                          unsigned long long value, int negative,
                          unsigned int base, int uppercase, int width,
                          int precision, int left, int zero_pad,
                          int show_sign, int space_sign, int alternate,
                          int pointer_value) {
    char digits[32];
    size_t digits_length = unsigned_to_text(value, base, uppercase, digits);
    if (precision == 0 && value == 0) {
        digits_length = 0;
    }
    int digit_zeroes =
        precision > (int)digits_length ? precision - (int)digits_length : 0;
    char sign = negative ? '-' : show_sign ? '+' : space_sign ? ' ' : '\0';
    char prefix[2];
    int prefix_length = 0;
    if (pointer_value || (alternate && base == 16 && value != 0)) {
        prefix[0] = '0';
        prefix[1] = uppercase ? 'X' : 'x';
        prefix_length = 2;
    } else if (alternate && base == 8 &&
               (digits_length == 0 || digits[0] != '0')) {
        prefix[0] = '0';
        prefix_length = 1;
    }
    int content_length = (sign != '\0') + prefix_length + digit_zeroes +
                         (int)digits_length;
    int padding = width > content_length ? width - content_length : 0;
    if (!left && !(zero_pad && precision < 0)) {
        writer_padding(writer, ' ', padding);
    }
    if (sign != '\0') {
        writer_char(writer, sign);
    }
    writer_text(writer, prefix, (size_t)prefix_length);
    if (!left && zero_pad && precision < 0) {
        writer_padding(writer, '0', padding);
    }
    writer_padding(writer, '0', digit_zeroes);
    writer_text(writer, digits, digits_length);
    if (left) {
        writer_padding(writer, ' ', padding);
    }
}

static void write_float(output_writer_t *writer, double value, int width,
                        int precision, int left, int zero_pad, int show_sign,
                        int space_sign) {
    if (precision < 0) {
        precision = 6;
    }
    if (precision > 6) {
        precision = 6;
    }
    int negative = value < 0.0;
    if (negative) {
        value = -value;
    }
    if (value != value) {
        writer_text(writer, "nan", 3);
        return;
    }
    if (value > 9000000000000000000.0) {
        writer_text(writer, "inf", 3);
        return;
    }

    unsigned long long scale = 1;
    for (int i = 0; i < precision; ++i) {
        scale *= 10;
    }
    unsigned long long whole = (unsigned long long)value;
    double fraction = value - (double)whole;
    unsigned long long fractional =
        (unsigned long long)(fraction * (double)scale + 0.5);
    if (fractional >= scale) {
        ++whole;
        fractional = 0;
    }

    char number[64];
    size_t length = unsigned_to_text(whole, 10, 0, number);
    if (precision != 0) {
        number[length++] = '.';
        unsigned long long place = scale / 10;
        for (int i = 0; i < precision; ++i) {
            number[length++] = (char)('0' + (fractional / place) % 10);
            place /= 10;
        }
    }
    char sign = negative ? '-' : show_sign ? '+' : space_sign ? ' ' : '\0';
    int total = (int)length + (sign != '\0');
    int padding = width > total ? width - total : 0;
    if (!left && !zero_pad) {
        writer_padding(writer, ' ', padding);
    }
    if (sign != '\0') {
        writer_char(writer, sign);
    }
    if (!left && zero_pad) {
        writer_padding(writer, '0', padding);
    }
    writer_text(writer, number, length);
    if (left) {
        writer_padding(writer, ' ', padding);
    }
}

int vsnprintf(char *buffer, size_t capacity, const char *format,
              va_list arguments) {
    output_writer_t writer = {buffer, capacity, 0};
    while (*format != '\0') {
        if (*format != '%') {
            writer_char(&writer, *format++);
            continue;
        }
        ++format;
        if (*format == '%') {
            writer_char(&writer, *format++);
            continue;
        }

        int left = 0;
        int zero_pad = 0;
        int show_sign = 0;
        int space_sign = 0;
        int alternate = 0;
        for (;;) {
            if (*format == '-') {
                left = 1;
            } else if (*format == '0') {
                zero_pad = 1;
            } else if (*format == '+') {
                show_sign = 1;
            } else if (*format == ' ') {
                space_sign = 1;
            } else if (*format == '#') {
                alternate = 1;
            } else {
                break;
            }
            ++format;
        }

        int width = 0;
        if (*format == '*') {
            width = va_arg(arguments, int);
            ++format;
            if (width < 0) {
                left = 1;
                width = -width;
            }
        } else {
            while (isdigit((unsigned char)*format)) {
                if (width < 4096) {
                    width = width * 10 + (*format - '0');
                    if (width > 4096) {
                        width = 4096;
                    }
                }
                ++format;
            }
        }

        int precision = -1;
        if (*format == '.') {
            ++format;
            precision = 0;
            if (*format == '*') {
                precision = va_arg(arguments, int);
                ++format;
                if (precision < 0) {
                    precision = -1;
                }
            } else {
                while (isdigit((unsigned char)*format)) {
                    if (precision < 4096) {
                        precision = precision * 10 + (*format - '0');
                        if (precision > 4096) {
                            precision = 4096;
                        }
                    }
                    ++format;
                }
            }
        }

        int length_modifier = 0;
        if (*format == 'h') {
            length_modifier = 1;
            ++format;
            if (*format == 'h') {
                length_modifier = 2;
                ++format;
            }
        } else if (*format == 'l') {
            length_modifier = 3;
            ++format;
            if (*format == 'l') {
                length_modifier = 4;
                ++format;
            }
        } else if (*format == 'z' || *format == 't') {
            length_modifier = 5;
            ++format;
        } else if (*format == 'j') {
            length_modifier = 4;
            ++format;
        } else if (*format == 'L') {
            length_modifier = 6;
            ++format;
        }

        char conversion = *format;
        if (conversion != '\0') {
            ++format;
        }
        if (conversion == 'd' || conversion == 'i') {
            long long signed_value;
            if (length_modifier == 4) {
                signed_value = va_arg(arguments, long long);
            } else if (length_modifier == 3 || length_modifier == 5) {
                signed_value = va_arg(arguments, long);
            } else {
                signed_value = va_arg(arguments, int);
                if (length_modifier == 1) {
                    signed_value = (short)signed_value;
                } else if (length_modifier == 2) {
                    signed_value = (signed char)signed_value;
                }
            }
            int negative = signed_value < 0;
            unsigned long long magnitude =
                negative ? (unsigned long long)(-(signed_value + 1)) + 1
                         : (unsigned long long)signed_value;
            write_integer(&writer, magnitude, negative, 10, 0, width,
                          precision, left, zero_pad, show_sign, space_sign, 0,
                          0);
        } else if (conversion == 'u' || conversion == 'o' ||
                   conversion == 'x' || conversion == 'X' ||
                   conversion == 'p') {
            unsigned long long value;
            if (conversion == 'p') {
                value = (uintptr_t)va_arg(arguments, void *);
            } else if (length_modifier == 4) {
                value = va_arg(arguments, unsigned long long);
            } else if (length_modifier == 3 || length_modifier == 5) {
                value = va_arg(arguments, unsigned long);
            } else {
                value = va_arg(arguments, unsigned int);
                if (length_modifier == 1) {
                    value = (unsigned short)value;
                } else if (length_modifier == 2) {
                    value = (unsigned char)value;
                }
            }
            unsigned int base =
                conversion == 'o' ? 8 : (conversion == 'x' || conversion == 'X')
                                           ? 16
                                           : 10;
            write_integer(&writer, value, 0, base, conversion == 'X', width,
                          precision, left, zero_pad, 0, 0, alternate,
                          conversion == 'p');
        } else if (conversion == 'c') {
            char character = (char)va_arg(arguments, int);
            int padding = width > 1 ? width - 1 : 0;
            if (!left) {
                writer_padding(&writer, ' ', padding);
            }
            writer_char(&writer, character);
            if (left) {
                writer_padding(&writer, ' ', padding);
            }
        } else if (conversion == 's') {
            const char *text = va_arg(arguments, const char *);
            if (text == 0) {
                text = "(null)";
            }
            size_t length = strlen(text);
            if (precision >= 0 && length > (size_t)precision) {
                length = (size_t)precision;
            }
            int padding = width > (int)length ? width - (int)length : 0;
            if (!left) {
                writer_padding(&writer, ' ', padding);
            }
            writer_text(&writer, text, length);
            if (left) {
                writer_padding(&writer, ' ', padding);
            }
        } else if (conversion == 'f' || conversion == 'F' ||
                   conversion == 'e' || conversion == 'E' ||
                   conversion == 'g' || conversion == 'G') {
            double value = va_arg(arguments, double);
            write_float(&writer, value, width, precision, left, zero_pad,
                        show_sign, space_sign);
        } else if (conversion == 'n') {
            int *count = va_arg(arguments, int *);
            *count = writer.length > INT_MAX ? INT_MAX : (int)writer.length;
        } else if (conversion != '\0') {
            writer_char(&writer, '%');
            writer_char(&writer, conversion);
        }
    }

    if (capacity != 0 && buffer != 0) {
        size_t end = writer.length < capacity ? writer.length : capacity - 1;
        buffer[end] = '\0';
    }
    return writer.length > INT_MAX ? INT_MAX : (int)writer.length;
}

int snprintf(char *buffer, size_t capacity, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int result = vsnprintf(buffer, capacity, format, arguments);
    va_end(arguments);
    return result;
}

static int parse_scan_integer(const char **input, int base, int width,
                              unsigned long long *value, int *negative) {
    const char *cursor = *input;
    int digits = 0;
    *negative = 0;
    if (*cursor == '+' || *cursor == '-') {
        *negative = *cursor == '-';
        ++cursor;
    }
    if (base == 0) {
        if (cursor[0] == '0' && (cursor[1] == 'x' || cursor[1] == 'X')) {
            base = 16;
            cursor += 2;
        } else if (cursor[0] == '0') {
            base = 8;
        } else {
            base = 10;
        }
    } else if (base == 16 && cursor[0] == '0' &&
               (cursor[1] == 'x' || cursor[1] == 'X')) {
        cursor += 2;
    }
    *value = 0;
    while (width != 0) {
        int digit = digit_value((unsigned char)*cursor);
        if (digit < 0 || digit >= base) {
            break;
        }
        *value = *value * (unsigned int)base + (unsigned int)digit;
        ++cursor;
        ++digits;
        if (width > 0) {
            --width;
        }
    }
    if (digits != 0) {
        *input = cursor;
    }
    return digits != 0;
}

int sscanf(const char *input, const char *format, ...) {
    if (input == 0 || format == 0) {
        return EOF;
    }
    const char *input_start = input;
    va_list arguments;
    va_start(arguments, format);
    int assignments = 0;
    while (*format != '\0') {
        if (isspace((unsigned char)*format)) {
            while (isspace((unsigned char)*format)) {
                ++format;
            }
            while (isspace((unsigned char)*input)) {
                ++input;
            }
            continue;
        }
        if (*format != '%') {
            if (*input != *format) {
                break;
            }
            ++input;
            ++format;
            continue;
        }
        ++format;
        if (*format == '%') {
            if (*input != '%') {
                break;
            }
            ++input;
            ++format;
            continue;
        }
        int suppress = 0;
        if (*format == '*') {
            suppress = 1;
            ++format;
        }
        int width = -1;
        if (isdigit((unsigned char)*format)) {
            width = 0;
            while (isdigit((unsigned char)*format)) {
                width = width * 10 + (*format++ - '0');
                if (width > 4096) {
                    width = 4096;
                }
            }
        }
        int length_modifier = 0;
        if (*format == 'h') {
            length_modifier = 1;
            ++format;
            if (*format == 'h') {
                length_modifier = 2;
                ++format;
            }
        } else if (*format == 'l') {
            length_modifier = 3;
            ++format;
            if (*format == 'l') {
                length_modifier = 4;
                ++format;
            }
        } else if (*format == 'z' || *format == 't') {
            length_modifier = 5;
            ++format;
        }
        char conversion = *format++;
        if (conversion != 'c' && conversion != '[' && conversion != 'n') {
            while (isspace((unsigned char)*input)) {
                ++input;
            }
        }
        if (conversion == 'd' || conversion == 'i' || conversion == 'u' ||
            conversion == 'x' || conversion == 'X' || conversion == 'o') {
            int base = conversion == 'i' ? 0 :
                       conversion == 'x' || conversion == 'X' ? 16 :
                       conversion == 'o' ? 8 : 10;
            unsigned long long value;
            int negative;
            const char *start = input;
            if (!parse_scan_integer(&input, base, width, &value, &negative)) {
                input = start;
                break;
            }
            if (!suppress) {
                if (conversion == 'd' || conversion == 'i') {
                    long long signed_value = negative ? -(long long)value
                                                      : (long long)value;
                    if (length_modifier == 4) {
                        *va_arg(arguments, long long *) = signed_value;
                    } else if (length_modifier == 3 || length_modifier == 5) {
                        *va_arg(arguments, long *) = (long)signed_value;
                    } else if (length_modifier == 1) {
                        *va_arg(arguments, short *) = (short)signed_value;
                    } else if (length_modifier == 2) {
                        *va_arg(arguments, signed char *) =
                            (signed char)signed_value;
                    } else {
                        *va_arg(arguments, int *) = (int)signed_value;
                    }
                } else {
                    if (length_modifier == 4) {
                        *va_arg(arguments, unsigned long long *) = value;
                    } else if (length_modifier == 3 || length_modifier == 5) {
                        *va_arg(arguments, unsigned long *) =
                            (unsigned long)value;
                    } else if (length_modifier == 1) {
                        *va_arg(arguments, unsigned short *) =
                            (unsigned short)value;
                    } else if (length_modifier == 2) {
                        *va_arg(arguments, unsigned char *) =
                            (unsigned char)value;
                    } else {
                        *va_arg(arguments, unsigned int *) = (unsigned int)value;
                    }
                }
                ++assignments;
            }
        } else if (conversion == 's') {
            size_t length = 0;
            char *destination = suppress ? 0 : va_arg(arguments, char *);
            while (*input != '\0' && !isspace((unsigned char)*input) &&
                   (width < 0 || length < (size_t)width)) {
                if (!suppress) {
                    destination[length] = *input;
                }
                ++input;
                ++length;
            }
            if (length == 0) {
                break;
            }
            if (!suppress) {
                destination[length] = '\0';
                ++assignments;
            }
        } else if (conversion == 'c') {
            int count = width < 0 ? 1 : width;
            if (strnlen(input, (size_t)count) != (size_t)count) {
                break;
            }
            if (!suppress) {
                char *destination = va_arg(arguments, char *);
                memcpy(destination, input, (size_t)count);
                ++assignments;
            }
            input += count;
        } else if (conversion == 'n') {
            if (!suppress) {
                *va_arg(arguments, int *) = (int)(input - input_start);
            }
        } else {
            break;
        }
    }
    va_end(arguments);
    return assignments;
}

int vprintf(const char *format, va_list arguments) {
    char buffer[1024];
    int length = vsnprintf(buffer, sizeof(buffer), format, arguments);
    if (length < 0) {
        return -1;
    }
    size_t output_length =
        (size_t)length < sizeof(buffer) ? (size_t)length : sizeof(buffer) - 1;
    int written = write_console(buffer, output_length);
    return written < 0 ? -1 : length;
}

int printf(const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int result = vprintf(format, arguments);
    va_end(arguments);
    return result;
}

int vfprintf(FILE *stream, const char *format, va_list arguments) {
    if (!stream_is_console(stream)) {
        errno = EROFS;
        return -1;
    }
    char buffer[1024];
    int length = vsnprintf(buffer, sizeof(buffer), format, arguments);
    if (length < 0) {
        return -1;
    }
    size_t output_length =
        (size_t)length < sizeof(buffer) ? (size_t)length : sizeof(buffer) - 1;
    int written = write_console(buffer, output_length);
    return written < 0 ? -1 : length;
}

int fprintf(FILE *stream, const char *format, ...) {
    va_list arguments;
    va_start(arguments, format);
    int result = vfprintf(stream, format, arguments);
    va_end(arguments);
    return result;
}

int fputs(const char *text, FILE *stream) {
    if (text == 0 || !stream_is_console(stream)) {
        errno = stream == 0 ? EINVAL : EROFS;
        return EOF;
    }
    return write_console(text, strlen(text)) < 0 ? EOF : 0;
}

int puts(const char *text) {
    if (fputs(text, stdout) == EOF || putchar('\n') == EOF) {
        return EOF;
    }
    return 0;
}

int putchar(int character) {
    char byte = (char)character;
    return write_console(&byte, 1) < 0 ? EOF : (unsigned char)byte;
}

int fflush(FILE *stream) {
    if (stream != 0 && !stream_is_console(stream)) {
        errno = EINVAL;
        return EOF;
    }
    return 0;
}

