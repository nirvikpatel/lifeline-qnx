/* Toolchain check: built with qcc on Windows, run on the QNX VM. Prints the uname -a fields. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/utsname.h>

int main(void)
{
    struct utsname u;
    if (uname(&u) != 0) {
        perror("uname");
        return EXIT_FAILURE;
    }
    printf("hello from lifeline: %s %s %s %s %s\n", u.sysname, u.nodename, u.release, u.version, u.machine);
    return EXIT_SUCCESS;
}
