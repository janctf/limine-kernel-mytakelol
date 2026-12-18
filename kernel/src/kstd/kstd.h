#include <stdint.h>
#ifndef KSTD_H
#define KSTD_H
void utoa(uint64_t value, char *buffer);
char* int_to_base_string(uint64_t value, char* buffer, int base);

#endif
