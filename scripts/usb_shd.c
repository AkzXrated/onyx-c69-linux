/*
 * WARNING: Unauthenticated USB-only bring-up debug shell (172.16.42.1:23).
 * Must NOT be used on networked, production, or daily-driver builds.
 * Binds strictly to the USB gadget address (172.16.42.1), never 0.0.0.0.
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int main(void) {
    signal(SIGCHLD, SIG_IGN);
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0)
        return 1;
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(23);
    addr.sin_addr.s_addr = inet_addr("172.16.42.1");

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(srv);
        return 1;
    }
    listen(srv, 4);

    for (;;) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) continue;
        if (fork() == 0) {
            close(srv);
            dup2(cli, 0);
            dup2(cli, 1);
            dup2(cli, 2);
            close(cli);
            char *argv[] = {"/bin/sh", "-i", NULL};
            char *envp[] = {"PATH=/bin:/sbin:/usr/bin:/usr/sbin", "HOME=/", "TERM=xterm", NULL};
            execve("/bin/sh", argv, envp);
            _exit(127);
        }
        close(cli);
    }
}
