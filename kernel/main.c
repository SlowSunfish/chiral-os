/* Where the hardware-specific startup code hands over. Start reading here. */
#include "gfx.h"
#include "../drivers/drivers.h"

void kmain(void) {
    screen_init();
    memory_init();
    gfx_start();            /* again: some screens need memory first */
    tasks_init();
    cpu_init();             /* from here on, interrupts are on */
    display_start();
    fs_init();
    drivers_init();
    input_start();
    bar_start();
    desktop_start();        /* apps/desktop.c, if it is built in */
    link_init();
    shell();
}
