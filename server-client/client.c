#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

// Simple TCP client for the "FSM in Linux" lab.
//
// Requirements (PDF):
// - client process runs 2 threads:
//   1) TCP recv thread: waits for server output and prints it
//   2) keyboard thread: reads setup byte and sends it to server
//
// Placeholder protocol:
// - Send 1 setup byte
// - Receive 1 output byte

#define SERVER_ADDR "127.0.0.1"
#define SERVER_PORT 12345

typedef struct {
    int sock_fd;
    volatile int stop;
} client_ctx_t;

static int parse_u8(const char *s, uint8_t *out);

static void *recv_thread(void *arg)
{
    client_ctx_t *ctx = (client_ctx_t *)arg;
    uint8_t b;

    while (!ctx->stop) {
        ssize_t n = recv(ctx->sock_fd, &b, 1, 0);
        if (n == 0) {
            fprintf(stderr, "[client] server disconnected\n");
            ctx->stop = 1;
            break;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[client] recv");
            ctx->stop = 1;
            break;
        }

        // Print received output byte
        printf("[client] received output: 0x%02X (%u)\n", b, b);
        fflush(stdout);
    }

    return NULL;
}

static void *keyboard_thread(void *arg)
{
    client_ctx_t *ctx = (client_ctx_t *)arg;

    // read line, send 1 setup byte.
    fprintf(stderr, "[client] enter setup byte (decimal or 0xHH). Type 'q' to quit.\n");
    char line[256];
    while (!ctx->stop) {
        fprintf(stderr, "> ");
        fflush(stderr);

        if (fgets(line, sizeof(line), stdin) == NULL) {
            if (errno == EINTR) continue;
            break;
        }

        uint8_t b;
        int pr = parse_u8(line, &b);
        if (pr == 1) {
            ctx->stop = 1;
            break;
        }
        if (pr != 0) {
            fprintf(stderr, "[client] invalid input. Examples: 12, 255, 0x2A, q\n");
            continue;
        }

        ssize_t n = send(ctx->sock_fd, &b, 1, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[client] send");
            ctx->stop = 1;
            break;
        }

        fprintf(stderr, "[client] sent setup byte: 0x%02X (%u)\n", b, b);
    }

    // Ensure recv thread is unblocked.
    shutdown(ctx->sock_fd, SHUT_RDWR);
    return NULL;
}

static int parse_u8(const char *s, uint8_t *out)
{
    // Accept "q" to quit.
    if (s[0] == 'q' && (s[1] == '\n' || s[1] == '\0')) return 1;

    int base = 10;
    if (strncmp(s, "0x", 2) == 0 || strncmp(s, "0X", 2) == 0) base = 16;

    errno = 0;
    char *end = NULL;
    long v = strtol(s, &end, base);
    if (errno != 0) return -1;
    if (end == s) return -1;
    // allow trailing newline/spaces
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
    if (*end != '\0') return -1;

    *out = (uint8_t)(v & 0xFF);
    return 0;
}

static int connect_to_server(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("[client] socket");
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(SERVER_PORT);
    if (inet_pton(AF_INET, SERVER_ADDR, &addr.sin_addr) != 1) {
        fprintf(stderr, "[client] inet_pton failed for %s\n", SERVER_ADDR);
        close(fd);
        return -1;
    }

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("[client] connect");
        close(fd);
        return -1;
    }

    fprintf(stderr, "[client] connected to %s:%d\n", SERVER_ADDR, SERVER_PORT);
    return fd;
}

int main(void)
{
    int sock = connect_to_server();
    if (sock < 0) return EXIT_FAILURE;

    client_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.sock_fd = sock;

    pthread_t recv_tid;
    if (pthread_create(&recv_tid, NULL, recv_thread, &ctx) != 0) {
        perror("[client] pthread_create(recv_thread)");
        close(sock);
        return EXIT_FAILURE;
    }

    pthread_t kb_tid;
    if (pthread_create(&kb_tid, NULL, keyboard_thread, &ctx) != 0) {
        perror("[client] pthread_create(keyboard_thread)");
        ctx.stop = 1;
        shutdown(sock, SHUT_RDWR);
        close(sock);
        pthread_join(recv_tid, NULL);
        return EXIT_FAILURE;
    }

    pthread_join(kb_tid, NULL);
    ctx.stop = 1;
    shutdown(sock, SHUT_RDWR);
    close(sock);
    pthread_join(recv_tid, NULL);
    return EXIT_SUCCESS;
}
