#ifndef TTL_DOOM_USER_API_H
#define TTL_DOOM_USER_API_H

#include <stddef.h>
#include <stdint.h>

uint64_t doom_syscall6(uint64_t number, uint64_t arg1, uint64_t arg2,
                       uint64_t arg3, uint64_t arg4, uint64_t arg5,
                       uint64_t arg6, uint64_t *result_rdx);
const uint8_t *doom_wad_data(size_t *size);
int doom_get_mouse_event(int *buttons, int *dx, int *dy);

#endif
