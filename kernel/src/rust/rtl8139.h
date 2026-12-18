#ifndef RTL8139_H
#define RTL8139_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool rtl8139_init(void);
bool rtl8139_is_ready(void);
bool rtl8139_get_mac(uint8_t *output);
bool rtl8139_send(const uint8_t *frame, size_t length);
size_t rtl8139_receive(uint8_t *output, size_t capacity);

#endif
