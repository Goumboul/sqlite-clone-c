#include <arpa/inet.h>
#include <errno.h>
#include <stdbool.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "pgwire/session.h"
#include "server.h"

#define LISTEN_BACKLOG 1

static volatile sig_atomic_t stop_requested = 0;

static void on_stop_signal(int signo)
{
    (void)signo;
    stop_requested = 1;
}

static bool install_signal_handlers(void)
{
    struct sigaction stop;
    struct sigaction ignore;

    memset(&stop, 0, sizeof(stop));
    stop.sa_handler = on_stop_signal;
    sigemptyset(&stop.sa_mask);

    memset(&ignore, 0, sizeof(ignore));
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);

    if (sigaction(SIGINT, &stop, NULL) == -1
        || sigaction(SIGTERM, &stop, NULL) == -1
        || sigaction(SIGHUP, &stop, NULL) == -1
        || sigaction(SIGPIPE, &ignore, NULL) == -1) {
        perror("sigaction");
        return false;
    }
    return true;
}

static int create_listening_socket(uint16_t port)
{
    int enable = 1;
    struct sockaddr_in address;
    int fd = socket(AF_INET, SOCK_STREAM, 0);

    if (fd == -1) {
        perror("socket");
        return -1;
    }
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable)) == -1) {
        perror("setsockopt");
        close(fd);
        return -1;
    }

    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
        perror("bind");
        close(fd);
        return -1;
    }
    if (listen(fd, LISTEN_BACKLOG) == -1) {
        perror("listen");
        close(fd);
        return -1;
    }
    return fd;
}

static void accept_clients(int listen_fd, Table *table)
{
    while (!stop_requested) {
        int client_fd = accept(listen_fd, NULL, NULL);

        if (client_fd == -1) {
            if (errno != EINTR) {
                perror("accept");
            }
            continue;
        }
        fprintf(stderr, "client connected\n");
        pg_handle_connection(client_fd, table);
        fprintf(stderr, "client disconnected\n");
        close(client_fd);
    }
}

int server_run(uint16_t port, Table *table)
{
    if (!install_signal_handlers()) {
        table_close(table);
        return EXIT_FAILURE;
    }

    int listen_fd = create_listening_socket(port);
    if (listen_fd == -1) {
        table_close(table);
        return EXIT_FAILURE;
    }

    accept_clients(listen_fd, table);
    close(listen_fd);
    return table_close(table) ? EXIT_SUCCESS : EXIT_FAILURE;
}
