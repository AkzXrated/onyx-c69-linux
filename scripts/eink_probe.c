/*
 * Safe low-voltage I2C probe for TPS6518x (@0x68) and Lattice MachXO3-4300 (@0x40)
 * on Onyx Boox C69HD (mainline Linux /dev/gpiochip1 + /dev/i2c-0).
 *
 * SAFETY: Strictly keeps TPS6518x vcom_ctrl (GPIO 48) and v3p3 (GPIO 99) LOW,
 * and NEVER sends any write to TPS6518x power-enable registers (0x01) or MXO
 * flash/erase commands. Read-only ID/status check only!
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int req_output_group(int chip_fd, const uint32_t *offsets, const uint64_t init_mask, uint32_t num) {
    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof(req));
    for (uint32_t i = 0; i < num; i++)
        req.offsets[i] = offsets[i];
    req.num_lines = num;
    req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
    req.config.num_attrs = 1;
    req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
    req.config.attrs[0].attr.values = init_mask;
    req.config.attrs[0].mask = (1ULL << num) - 1;
    strncpy(req.consumer, "c69-eink-probe", sizeof(req.consumer) - 1);
    if (ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        perror("GPIO_V2_GET_LINE_IOCTL");
        return -1;
    }
    return req.fd;
}

static int set_line_vals(int line_fd, uint64_t vals, uint64_t mask) {
    struct gpio_v2_line_values lv = { .bits = vals, .mask = mask };
    if (ioctl(line_fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv) < 0) {
        perror("GPIO_V2_LINE_SET_VALUES_IOCTL");
        return -1;
    }
    return 0;
}

static int i2c_read_reg(int fd, uint8_t addr, uint8_t reg, uint8_t *val) {
    struct i2c_msg msgs[2];
    msgs[0].addr = addr; msgs[0].flags = 0;         msgs[0].len = 1; msgs[0].buf = &reg;
    msgs[1].addr = addr; msgs[1].flags = I2C_M_RD;  msgs[1].len = 1; msgs[1].buf = val;
    struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &data);
}

static int i2c_cmd_read(int fd, uint8_t addr, const uint8_t *cmd, uint16_t cmdlen, uint8_t *out, uint16_t outlen) {
    struct i2c_msg msgs[2];
    msgs[0].addr = addr; msgs[0].flags = 0;        msgs[0].len = cmdlen; msgs[0].buf = (uint8_t *)cmd;
    msgs[1].addr = addr; msgs[1].flags = I2C_M_RD; msgs[1].len = outlen; msgs[1].buf = out;
    struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &data);
}

int main(int argc, char **argv) {
    int do_mxo = (argc > 1 && strcmp(argv[1], "--mxo") == 0);
    int chip_fd = open("/dev/gpiochip1", O_RDWR);
    if (chip_fd < 0) { perror("/dev/gpiochip1"); return 1; }
    int i2c_fd = open("/dev/i2c-0", O_RDWR);
    if (i2c_fd < 0) { perror("/dev/i2c-0"); close(chip_fd); return 1; }

    /* TPS6518x safe wake: wakeup(46)=1, vcom_ctrl(48)=0, v3p3(99)=0 */
    const uint32_t tps_pins[3] = {46, 48, 99};
    int tps_fd = req_output_group(chip_fd, tps_pins, 0b001, 3);
    if (tps_fd >= 0) {
        usleep(10000);
        uint8_t regs[] = {0x00, 0x01, 0x03, 0x04, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0f, 0x10};
        printf("=== TPS6518x @ 0x68 (low-voltage wake only) ===\n");
        for (size_t i = 0; i < sizeof(regs); i++) {
            uint8_t v = 0;
            if (i2c_read_reg(i2c_fd, 0x68, regs[i], &v) >= 0)
                printf("  reg 0x%02x = 0x%02x\n", regs[i], v);
            else
                printf("  reg 0x%02x = ERR (%s)\n", regs[i], strerror(errno));
        }
        /* Put TPS6518x back to sleep */
        set_line_vals(tps_fd, 0b000, 0b111);
        close(tps_fd);
    }

    if (do_mxo) {
        /* MXO4300 wake (NO program mode!): core_en(98)=1, prog_en(28)=1, standby(37)=1, reset(39)=0 -> 1 */
        const uint32_t mxo_pins[4] = {98, 28, 37, 39};
        int mxo_fd = req_output_group(chip_fd, mxo_pins, 0b0111, 4);
        if (mxo_fd >= 0) {
            usleep(15000);
            set_line_vals(mxo_fd, 0b1111, 0b1111); /* deassert reset */
            usleep(15000);
            /* Standard Lattice MachXO3 READ_DEVICE_ID: 0xE0 0x00 0x00 0x00 -> 4 bytes */
            const uint8_t cmd_id[4] = {0xE0, 0x00, 0x00, 0x00};
            uint8_t id[4] = {0};
            printf("=== MXO4300 @ 0x40 (READ_DEVICE_ID, no flash writes) ===\n");
            if (i2c_cmd_read(i2c_fd, 0x40, cmd_id, 4, id, 4) >= 0)
                printf("  chip_id = 0x%02x%02x%02x%02x (expect 0x43402b41)\n", id[0], id[1], id[2], id[3]);
            else
                printf("  READ_DEVICE_ID ERR (%s)\n", strerror(errno));
            /* Clean power down */
            set_line_vals(mxo_fd, 0b0000, 0b1111);
            close(mxo_fd);
        }
    }

    close(i2c_fd);
    close(chip_fd);
    return 0;
}
