#include "doomgeneric.h"

static char argument_program[] = "doom";
static char argument_iwad[] = "-iwad";
static char argument_wad[] = "doom1.wad";
static char *arguments[] = {
    argument_program,
    argument_iwad,
    argument_wad,
    0,
};

__attribute__((section(".text.start"), noreturn))
void doom_user_main(void) {
    doomgeneric_Create(3, arguments);
    for (;;) {
        doomgeneric_Tick();
    }
}
