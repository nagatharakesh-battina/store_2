/* main.c - the TCP server.
 * The main thread does ONE job: accept new connections.
 * For every connection it starts a new thread (handle_client), so many
 * customers and admins are served at the same time. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include "store.h"

#define DEFAULT_PORT 8080
#define BACKLOG      128

int main(int argc, char *argv[]) {
    int port = (argc > 1) ? atoi(argv[1]) : DEFAULT_PORT;
    signal(SIGPIPE, SIG_IGN);              /* don't crash if a client vanishes mid-reply */

    store_init();                          /* load starting products */

    /* 1. create a TCP socket */
    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return 1; }

    int yes = 1;                           /* allow quick restart on the same port */
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);

    /* 2. bind it to our port on all network interfaces */
    struct sockaddr_in addr = {0};
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);
    if (bind(server_fd, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }

    /* 3. start listening */
    if (listen(server_fd, BACKLOG) < 0) { perror("listen"); return 1; }
    printf("[server] online store listening on port %d (admin login: %s / %s)\n",
           port, ADMIN_USER, ADMIN_PASS);
    fflush(stdout);

    /* 4. accept loop: one new thread per client */
    for (;;) {
        struct sockaddr_in cli;
        socklen_t len = sizeof cli;
        int cfd = accept(server_fd, (struct sockaddr *)&cli, &len);
        if (cfd < 0) { perror("accept"); continue; }

        int now = __sync_add_and_fetch(&active_clients, 1);
        printf("[server] client connected from %s:%d (%d connected)\n",
               inet_ntoa(cli.sin_addr), ntohs(cli.sin_port), now);
        fflush(stdout);

        int *arg = malloc(sizeof *arg);
        if (!arg) { close(cfd); __sync_sub_and_fetch(&active_clients, 1); continue; }
        *arg = cfd;

        pthread_t tid;
        if (pthread_create(&tid, NULL, handle_client, arg) != 0) {
            perror("pthread_create");
            close(cfd); free(arg);
            __sync_sub_and_fetch(&active_clients, 1);
            continue;
        }
        pthread_detach(tid);               /* thread frees itself when it ends */
    }
}
