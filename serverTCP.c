#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/select.h>

#define MYPORT 3333
#define BACKLOG 10
#define MAXDATASIZE 512
#define MAX_CLIENTS FD_SETSIZE

int main(void) {
    int listen_fd, new_fd;
    struct sockaddr_in my_addr, their_addr;
    socklen_t sin_size;
    char buf[MAXDATASIZE];
    int yes = 1;
    int client_fds[MAX_CLIENTS];

    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_fds[i] = -1;
    }

    if ((listen_fd = socket(AF_INET, SOCK_STREAM, 0)) == -1) {
        perror("socket");
        exit(1);
    }

    if (setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int)) == -1) {
        perror("setsockopt");
        close(listen_fd);
        exit(1);
    }

    my_addr.sin_family = AF_INET;
    my_addr.sin_port = htons(MYPORT);
    my_addr.sin_addr.s_addr = INADDR_ANY;
    memset(&(my_addr.sin_zero), '\0', 8);

    if (bind(listen_fd, (struct sockaddr *)&my_addr, sizeof(struct sockaddr)) == -1) {
        perror("bind");
        close(listen_fd);
        exit(1);
    }

    if (listen(listen_fd, BACKLOG) == -1) {
        perror("listen");
        close(listen_fd);
        exit(1);
    }

    printf("----- PROGRAM CHATTING MULTI-CLIENT TCP (Server) -----\n");
    printf("Server menunggu koneksi di port %d ...\n", MYPORT);

    fd_set readfds;

    while (1) {
        FD_ZERO(&readfds);
        FD_SET(listen_fd, &readfds);
        int max_fd = listen_fd;

        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (client_fds[i] != -1) {
                FD_SET(client_fds[i], &readfds);
                if (client_fds[i] > max_fd) {
                    max_fd = client_fds[i];
                }
            }
        }

        int activity = select(max_fd + 1, &readfds, NULL, NULL, NULL);
        if (activity < 0 && errno != EINTR) {
            perror("select");
            break;
        }

        // Cek koneksi masuk baru
        if (FD_ISSET(listen_fd, &readfds)) {
            sin_size = sizeof their_addr;
            new_fd = accept(listen_fd, (struct sockaddr *)&their_addr, &sin_size);
            if (new_fd == -1) {
                perror("accept");
            } else {
                int added = 0;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (client_fds[i] == -1) {
                        client_fds[i] = new_fd;
                        added = 1;
                        break;
                    }
                }
                if (!added) {
                    const char *full_msg = "Server penuh.\n";
                    send(new_fd, full_msg, strlen(full_msg), 0);
                    close(new_fd);
                } else {
                    printf("[INFO] Koneksi baru dari %s (fd=%d)\n",
                           inet_ntoa(their_addr.sin_addr), new_fd);
                }
            }
        }

        // Cek pesan masuk dari seluruh client aktif
        for (int i = 0; i < MAX_CLIENTS; i++) {
            int fd = client_fds[i];
            if (fd != -1 && FD_ISSET(fd, &readfds)) {
                ssize_t numbytes = recv(fd, buf, MAXDATASIZE - 1, 0);
                if (numbytes <= 0) {
                    if (numbytes == -1) {
                        perror("recv");
                    } else {
                        printf("[INFO] Client fd=%d memutuskan koneksi.\n", fd);
                    }
                    close(fd);
                    client_fds[i] = -1;
                } else {
                    buf[numbytes] = '\0';
                    printf("[BROADCAST] %s\n", buf);

                    // Siarkan ke seluruh client lain yang terhubung
                    for (int j = 0; j < MAX_CLIENTS; j++) {
                        if (client_fds[j] != -1 && client_fds[j] != fd) {
                            if (send(client_fds[j], buf, (size_t)numbytes, 0) == -1) {
                                perror("send");
                            }
                        }
                    }
                }
            }
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (client_fds[i] != -1) {
            close(client_fds[i]);
        }
    }
    close(listen_fd);
    return 0;
}