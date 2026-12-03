#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netdb.h>

#define MYPORT "4950"      // port sebagai string untuk getaddrinfo
#define MAXBUFLEN 512
#define MAX_CLIENTS 100
#define MAXNAME 50

typedef struct {
    struct sockaddr_storage addr;
    socklen_t addr_len;
    char username[MAXNAME];
    int active;
} ClientInfo;

int start_udp_server_and_loop(void);

static void trim_newline(char *str) {
    str[strcspn(str, "\r\n")] = '\0';
}

// Mengecek apakah paket berasal dari client (IP + Port) yang sama
static int is_same_client(const struct sockaddr_storage *a, const struct sockaddr_storage *b) {
    if (a->ss_family != b->ss_family) return 0;

    if (a->ss_family == AF_INET) {
        const struct sockaddr_in *sa = (const struct sockaddr_in *)a;
        const struct sockaddr_in *sb = (const struct sockaddr_in *)b;
        return (sa->sin_port == sb->sin_port) &&
               (sa->sin_addr.s_addr == sb->sin_addr.s_addr);
    } else if (a->ss_family == AF_INET6) {
        const struct sockaddr_in6 *sa = (const struct sockaddr_in6 *)a;
        const struct sockaddr_in6 *sb = (const struct sockaddr_in6 *)b;
        return (sa->sin6_port == sb->sin6_port) &&
               (memcmp(&sa->sin6_addr, &sb->sin6_addr, sizeof(struct in6_addr)) == 0);
    }
    return 0;
}

// Mencari indeks client yang sudah terdaftar
static int find_client(ClientInfo clients[], const struct sockaddr_storage *addr) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && is_same_client(&clients[i].addr, addr)) {
            return i;
        }
    }
    return -1;
}

// Mengirim pesan broadcast ke seluruh client terdaftar (kecuali pengirim)
static void broadcast_message(int sockfd, ClientInfo clients[], const char *msg, int exclude_idx) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].active && i != exclude_idx) {
            if (sendto(sockfd, msg, strlen(msg), 0,
                       (struct sockaddr *)&clients[i].addr, clients[i].addr_len) == -1) {
                perror("sendto broadcast");
            }
        }
    }
}

int main(void) {
    printf("----- PROGRAM CHATTING MULTI-CLIENT UDP (Server) -----\n");
    return start_udp_server_and_loop();
}

int start_udp_server_and_loop(void) {
    int sockfd;
    struct addrinfo hints, *servinfo, *p;
    int rv;
    struct sockaddr_storage their_addr;
    socklen_t addr_len;
    char buf[MAXBUFLEN];
    char outbuf[MAXBUFLEN + MAXNAME + 32];
    char s[INET6_ADDRSTRLEN];
    ssize_t numbytes;

    ClientInfo clients[MAX_CLIENTS];
    memset(clients, 0, sizeof(clients));

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;      // Mendukung IPv4 maupun IPv6
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_PASSIVE;      // Gunakan alamat lokal

    if ((rv = getaddrinfo(NULL, MYPORT, &hints, &servinfo)) != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rv));
        return 1;
    }

    // Bind ke hasil pertama yang valid
    for (p = servinfo; p != NULL; p = p->ai_next) {
        sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sockfd == -1) {
            perror("socket");
            continue;
        }

        // Jika socket IPv6 terpilih, izinkan juga koneksi IPv4 (dual-stack)
        if (p->ai_family == AF_INET6) {
            int no = 0;
            setsockopt(sockfd, IPPROTO_IPV6, IPV6_V6ONLY, &no, sizeof(no));
        }

        if (bind(sockfd, p->ai_addr, p->ai_addrlen) == -1) {
            close(sockfd);
            perror("bind");
            continue;
        }
        break;
    }

    if (p == NULL) {
        fprintf(stderr, "Gagal bind socket\n");
        freeaddrinfo(servinfo);
        return 2;
    }

    freeaddrinfo(servinfo);

    printf("Server UDP: menunggu registrasi dan pesan di port %s ...\n", MYPORT);

    while (1) {
        addr_len = sizeof their_addr;
        numbytes = recvfrom(sockfd, buf, MAXBUFLEN - 1, 0,
                            (struct sockaddr *)&their_addr, &addr_len);
        if (numbytes == -1) {
            perror("recvfrom");
            continue;
        }
        buf[numbytes] = '\0';
        trim_newline(buf);

        // Ekstrak IP dan Port pengirim untuk log server
        unsigned short sender_port = 0;
        if (their_addr.ss_family == AF_INET) {
            struct sockaddr_in *sa = (struct sockaddr_in *)&their_addr;
            inet_ntop(AF_INET, &(sa->sin_addr), s, sizeof s);
            sender_port = ntohs(sa->sin_port);
        } else {
            struct sockaddr_in6 *sa6 = (struct sockaddr_in6 *)&their_addr;
            inet_ntop(AF_INET6, &(sa6->sin6_addr), s, sizeof s);
            sender_port = ntohs(sa6->sin6_port);
        }

        int idx = find_client(clients, &their_addr);

        // 1. Cek paket registrasi: "JOIN : <username>"
        if (strncmp(buf, "JOIN : ", 7) == 0) {
            const char *uname = buf + 7;
            if (strlen(uname) == 0) uname = "Anonymous";

            if (idx != -1) {
                // Perbarui username jika client sudah pernah terdaftar
                strncpy(clients[idx].username, uname, MAXNAME - 1);
                clients[idx].username[MAXNAME - 1] = '\0';
            } else {
                // Cari slot kosong untuk client baru
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) {
                    if (!clients[i].active) {
                        slot = i;
                        break;
                    }
                }
                if (slot == -1) {
                    const char *full = "[System]: Server penuh.";
                    sendto(sockfd, full, strlen(full), 0,
                           (struct sockaddr *)&their_addr, addr_len);
                    continue;
                }

                clients[slot].addr = their_addr;
                clients[slot].addr_len = addr_len;
                strncpy(clients[slot].username, uname, MAXNAME - 1);
                clients[slot].username[MAXNAME - 1] = '\0';
                clients[slot].active = 1;
                idx = slot;
            }

            printf("[REGISTER] %s:%u -> '%s' (slot=%d)\n",
                   s, sender_port, clients[idx].username, idx);

            // Beri konfirmasi ke client yang baru bergabung
            snprintf(outbuf, sizeof(outbuf),
                     "[System]: Registrasi berhasil sebagai '%s'.", clients[idx].username);
            sendto(sockfd, outbuf, strlen(outbuf), 0,
                   (struct sockaddr *)&their_addr, addr_len);

            // Siarkan ke client lain bahwa pengguna baru bergabung
            snprintf(outbuf, sizeof(outbuf),
                     "[System]: %s bergabung ke chat.", clients[idx].username);
            broadcast_message(sockfd, clients, outbuf, idx);
            continue;
        }

        // Tolak jika client belum mengirim paket JOIN
        if (idx == -1) {
            printf("[REJECT] Paket dari %s:%u belum terdaftar: \"%s\"\n", s, sender_port, buf);
            const char *err = "[System]: Belum terdaftar. Kirim 'JOIN : <username>' dulu.";
            sendto(sockfd, err, strlen(err), 0,
                   (struct sockaddr *)&their_addr, addr_len);
            continue;
        }

        // 2. Cek jika client keluar dari chat
        if (strcasecmp(buf, "QUIT") == 0) {
            printf("[LEAVE] %s (%s:%u) keluar.\n", clients[idx].username, s, sender_port);
            snprintf(outbuf, sizeof(outbuf),
                     "[System]: %s meninggalkan chat.", clients[idx].username);
            clients[idx].active = 0;
            broadcast_message(sockfd, clients, outbuf, idx);
            continue;
        }

        // 3. Siarkan pesan chat ke semua client terdaftar lainnya
        printf("[%s:%u | %s]: %s\n", s, sender_port, clients[idx].username, buf);
        snprintf(outbuf, sizeof(outbuf), "[%s]: %s", clients[idx].username, buf);
        broadcast_message(sockfd, clients, outbuf, idx);
    }

    close(sockfd);
    return 0;
}