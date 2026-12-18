#ifndef KMALLOC_H
#define KMALLOC_H
#include <stddef.h>
void* kmalloc(size_t bytes);
void kfree(void* ptr);
#endif
