#ifndef TTL_DOOM_STDIO_H
#define TTL_DOOM_STDIO_H

#include <stdarg.h>
#include <stddef.h>

typedef struct doom_file FILE;

#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

int printf(const char *format, ...);
int vprintf(const char *format, va_list arguments);
int fprintf(FILE *stream, const char *format, ...);
int vfprintf(FILE *stream, const char *format, va_list arguments);
int snprintf(char *buffer, size_t capacity, const char *format, ...);
int vsnprintf(char *buffer, size_t capacity, const char *format,
              va_list arguments);
int sscanf(const char *input, const char *format, ...);
int puts(const char *text);
int putchar(int character);
int fputs(const char *text, FILE *stream);
int fflush(FILE *stream);
int fileno(FILE *stream);
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *stream);
size_t fread(void *buffer, size_t size, size_t count, FILE *stream);
size_t fwrite(const void *buffer, size_t size, size_t count, FILE *stream);
int fseek(FILE *stream, long offset, int origin);
long ftell(FILE *stream);
int remove(const char *path);
int rename(const char *old_path, const char *new_path);

#endif
