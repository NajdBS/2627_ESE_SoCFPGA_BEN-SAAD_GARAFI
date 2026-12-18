#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define GPIO1_BASE       0xFF709000UL
#define GPIO1_SPAN       0x1000UL
#define GPIO_SWPORTA_DR  0x00
#define GPIO_SWPORTA_DDR 0x04
#define HPS_LED_BIT      (1U << 24)

int main(void)
{
    int fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (fd < 0) {
        perror("open /dev/mem");
        return EXIT_FAILURE;
    }

    void *map = mmap(NULL, GPIO1_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, fd, GPIO1_BASE);
    if (map == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return EXIT_FAILURE;
    }

    volatile uint32_t *gpio_dr = (volatile uint32_t *)((uintptr_t)map + GPIO_SWPORTA_DR);
    volatile uint32_t *gpio_ddr = (volatile uint32_t *)((uintptr_t)map + GPIO_SWPORTA_DDR);

    /* Configure GPIO1[24] (HPS_GPIO53) as output */
    *gpio_ddr |= HPS_LED_BIT;

    for (int i = 0; i < 10; i++) {
        *gpio_dr |= HPS_LED_BIT;
        usleep(500000);
        *gpio_dr &= ~HPS_LED_BIT;
        usleep(500000);
    }

    if (munmap(map, GPIO1_SPAN) < 0) {
        perror("munmap");
        close(fd);
        return EXIT_FAILURE;
    }

    close(fd);
    return EXIT_SUCCESS;
}
