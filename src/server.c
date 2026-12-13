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

#include "server.h"

#define RECV_BUFFER_SIZE 4096
#define LISTEN_BACKLOG 1
#define HEX_BYTES_PER_LINE 16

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

static void dump_hex(const unsigned char *data, size_t length)
{
    for (size_t i = 0; i < length; i++) {
        bool line_end = (i % HEX_BYTES_PER_LINE == HEX_BYTES_PER_LINE - 1)
                        || i == length - 1;
        fprintf(stderr, "%02x%s", data[i], line_end ? "\n" : " ");
    }
}

static void serve_client(int client_fd)
{
    unsigned char buffer[RECV_BUFFER_SIZE];

    while (!stop_requested) {
        ssize_t received = recv(client_fd, buffer, sizeof(buffer), 0);

        if (received == 0) {
            fprintf(stderr, "client disconnected\n");
            return;
        }
        if (received == -1) {
            if (errno != EINTR) {
                perror("recv");
                return;
            }
            continue;
        }
        dump_hex(buffer, (size_t)received);
    }
}

static void accept_clients(int listen_fd)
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
        serve_client(client_fd);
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

    accept_clients(listen_fd);
    close(listen_fd);
    table_close(table);
    return EXIT_SUCCESS;
}
