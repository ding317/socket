#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <netdb.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/select.h>

#define PORT "3333"
#define MAXDATASIZE 512
#define MAXNAME 50

static void trim_newline(char *str) {
    str[strcspn(str, "\r\n")] = '\0';
}

int main(void) {
    char host[256];
    char username[MAXNAME];
    char input[400];
    char sendbuf[MAXDATASIZE];
    char recvbuf[MAXDATASIZE];

    printf("----- PROGRAM CHATTING MULTI-CLIENT TCP (Client) -----\n");
    printf("To (hostname or IP): ");
    if (fgets(host, sizeof(host), stdin) == NULL) return 0;
    trim_newline(host);

    printf("Masukkan username: ");
    if (fgets(username, sizeof(username), stdin) == NULL) return 0;
    trim_newline(username);
    if (strlen(username) == 0) {
        strcpy(username, "Anonymous");
    }

    struct addrinfo hints, *servinfo, *p;
    int rv, sockfd;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    if ((rv = getaddrinfo(host, PORT, &hints, &servinfo)) != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rv));
        return 1;
    }

    for (p = servinfo; p != NULL; p = p->ai_next) {
        sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sockfd == -1) {
            perror("socket");
            continue;
        }
        if (connect(sockfd, p->ai_addr, p->ai_addrlen) == -1) {
            close(sockfd);
            perror("connect");
            continue;
        }
        break;
    }

    if (p == NULL) {
        fprintf(stderr, "Tidak bisa connect ke server\n");
        freeaddrinfo(servinfo);
        return 2;
    }

    freeaddrinfo(servinfo);

    // Kirim notifikasi bergabung ke server
    snprintf(sendbuf, sizeof(sendbuf), "[System]: %s bergabung ke chat.", username);
    send(sockfd, sendbuf, strlen(sendbuf), 0);

    printf("Terhubung sebagai '%s'. Ketik 'quit' untuk keluar.\n", username);
    printf("> ");
    fflush(stdout);

    fd_set readfds;
    while (1) {
        FD_ZERO(&readfds);
        FD_SET(STDIN_FILENO, &readfds);
        FD_SET(sockfd, &readfds);
        int max_fd = (sockfd > STDIN_FILENO) ? sockfd : STDIN_FILENO;

        if (select(max_fd + 1, &readfds, NULL, NULL, NULL) < 0) {
            perror("select");
            break;
        }

        // Terima pesan broadcast secara real-time
        if (FD_ISSET(sockfd, &readfds)) {
            ssize_t numbytes = recv(sockfd, recvbuf, MAXDATASIZE - 1, 0);
            if (numbytes <= 0) {
                if (numbytes == -1) perror("recv");
                else printf("\nServer menutup koneksi.\n");
                break;
            }
            recvbuf[numbytes] = '\0';
            printf("\r%s\n> ", recvbuf);
            fflush(stdout);
        }

        // Kirim pesan dari input keyboard
        if (FD_ISSET(STDIN_FILENO, &readfds)) {
            if (fgets(input, sizeof(input), stdin) == NULL) break;
            trim_newline(input);

            if (strcmp(input, "quit") == 0) break;
            if (strlen(input) > 0) {
                snprintf(sendbuf, sizeof(sendbuf), "[%s]: %s", username, input);
                if (send(sockfd, sendbuf, strlen(sendbuf), 0) == -1) {
                    perror("send");
                    break;
                }
            }
            printf("> ");
            fflush(stdout);
        }
    }

    close(sockfd);
    return 0;
}