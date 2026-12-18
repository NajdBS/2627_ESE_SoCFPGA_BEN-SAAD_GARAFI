#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define LED_BRIGHTNESS_PATH "/sys/class/leds/hps_led0/brightness"

int main(void)
{
    int fd = open(LED_BRIGHTNESS_PATH, O_WRONLY);
    if (fd < 0) {
        perror("open " LED_BRIGHTNESS_PATH);
        return EXIT_FAILURE;
    }

    for (int i = 0; i < 10; i++) {
        if (write(fd, "1", 1) != 1) {
            perror("write 1");
            close(fd);
            return EXIT_FAILURE;
        }
        usleep(500000);

        if (write(fd, "0", 1) != 1) {
            perror("write 0");
            close(fd);
            return EXIT_FAILURE;
        }
        usleep(500000);
    }

    close(fd);
    return EXIT_SUCCESS;
}
