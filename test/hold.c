#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

int run_hold_test(void)
{
    int fd = open("/dev/sbpipe0", O_RDWR);

    if (fd < 0) {
        perror("open");
        return 1;
    }

    printf("Device is open. Press Enter to close.\n");
    getchar();

    close(fd);
    printf("Device closed.\n");

    return 0;
}