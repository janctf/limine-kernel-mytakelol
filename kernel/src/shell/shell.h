#ifndef SHELL_H
#define SHELL_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

void shell_run(void);
void shell_write_output(const char *text);
size_t shell_execute_user_command(const char *command, char *output,
                                  size_t capacity);
bool shell_request_gui_app(uint64_t app_id);
bool shell_gui_app_pending(void);
uint32_t shell_take_gui_app_request(void);

#endif
