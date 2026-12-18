#ifndef NETWORK_H
#define NETWORK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool network_init(void);
bool network_is_ready(void);
bool network_ping_ipv4(uint32_t address);
bool network_resolve_ipv4(const char *host, uint32_t *out_address);
bool network_http_get(const char *url, char *output, size_t capacity, size_t *out_length);

#endif
