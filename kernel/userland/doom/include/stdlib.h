#ifndef TTL_DOOM_STDLIB_H
#define TTL_DOOM_STDLIB_H

#include <stddef.h>

void *malloc(size_t size);
void *calloc(size_t count, size_t size);
void *realloc(void *pointer, size_t size);
void free(void *pointer);
int atoi(const char *text);
long strtol(const char *text, char **end, int base);
unsigned long strtoul(const char *text, char **end, int base);
double atof(const char *text);
double strtod(const char *text, char **end);
int abs(int value);
void exit(int status) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
char *getenv(const char *name);
int system(const char *command);
int rand(void);
void srand(unsigned int seed);

#endif
