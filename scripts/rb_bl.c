/* SPDX-License-Identifier: GPL-2.0 */
/* Reboot directly into Qualcomm ABL fastboot via pon@800 reboot-mode. */
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
	sync();
	syscall(SYS_reboot, 0xfee1dead, 672274793, 0xa1b2c3d4, "bootloader");
	return 1;
}
