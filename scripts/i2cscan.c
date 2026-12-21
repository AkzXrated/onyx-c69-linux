/* Tiny static I2C bus scanner for mainline bring-up */
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv) {
    const char *dev = argc > 1 ? argv[1] : "/dev/i2c-0";
    int fd = open(dev, O_RDWR);
    if (fd < 0) { perror(dev); return 1; }
    printf("Scanning %s:\n", dev);
    for (int addr = 0x03; addr <= 0x77; addr++) {
        if (ioctl(fd, I2C_SLAVE, addr) < 0) continue;
        unsigned char buf;
        if (read(fd, &buf, 1) >= 0) {
            printf("  FOUND: 0x%02x\n", addr);
        }
    }
    close(fd);
    return 0;
}
