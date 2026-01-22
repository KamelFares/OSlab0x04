#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

// Simple TCP server for the "FSM in Linux" lab.
//
// Placeholder protocol:
// - Client sends 1 byte = setup byte
// - Server sends 1 byte = output byte on ENTER press
//
// Later you can replace `compute_output_byte()` with your real FSM implementation.

#define LISTEN_ADDR "127.0.0.1"
#define LISTEN_PORT 12345

typedef struct {
    int client_fd;

    pthread_mutex_t lock;
    pthread_cond_t cv;
    uint8_t last_setup;
    uint32_t enter_press_count;

    // Placeholder continuous-mode config
    int continuous_enabled;
    unsigned period_ms; // 100..12700 (placeholder mapping)
} shared_state_t;

static volatile sig_atomic_t g_stop = 0;

static void on_sigint(int sig)
{
    (void)sig;
    g_stop = 1;
}

static uint8_t compute_output_byte(const shared_state_t *st)
{
    // Placeholder output logic.
    // Replace with your FSM output encoding.
    return (uint8_t)(st->last_setup + (uint8_t)st->enter_press_count);
}

static void decode_setup_byte(shared_state_t *st, uint8_t setup)
{
    // Placeholder setup decoding for continuous mode until the freeRTOS spec is known:
    // - bit7: continuous enable
    // - bits0..6: period in 100ms steps (1..127)
    st->continuous_enabled = (setup & 0x80) ? 1 : 0;
    unsigned steps = (unsigned)(setup & 0x7F);
    if (steps == 0) steps = 1;
    st->period_ms = steps * 100U;
}

static void *rx_thread(void *arg)
{
    shared_state_t *st = (shared_state_t *)arg;
    uint8_t b;

    while (!g_stop) {
        ssize_t n = recv(st->client_fd, &b, 1, 0);
        if (n == 0) {
            fprintf(stderr, "[server] client disconnected\n");
            g_stop = 1;
            break;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[server] recv");
            g_stop = 1;
            break;
        }

        pthread_mutex_lock(&st->lock);
        st->last_setup = b;
        decode_setup_byte(st, b);
        pthread_cond_broadcast(&st->cv);
        int cont = st->continuous_enabled;
        unsigned per = st->period_ms;
        pthread_mutex_unlock(&st->lock);

        fprintf(stderr,
                "[server] received setup byte: 0x%02X (%u) -> continuous=%d period=%ums\n",
                b, b, cont, per);
    }

    return NULL;
}

static void *tx_periodic_thread(void *arg)
{
    shared_state_t *st = (shared_state_t *)arg;

    while (!g_stop) {
        pthread_mutex_lock(&st->lock);
        while (!g_stop && !st->continuous_enabled) {
            pthread_cond_wait(&st->cv, &st->lock);
        }
        unsigned period_ms = st->period_ms;
        pthread_mutex_unlock(&st->lock);

        if (g_stop) break;

        // Sleep in small chunks to react quickly to config changes/stop.
        unsigned slept = 0;
        while (!g_stop) {
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = 50L * 1000L * 1000L; // 50ms
            nanosleep(&ts, NULL);
            slept += 50;

            pthread_mutex_lock(&st->lock);
            int cont = st->continuous_enabled;
            unsigned new_period = st->period_ms;
            pthread_mutex_unlock(&st->lock);

            if (!cont) break;
            if (new_period != period_ms) {
                period_ms = new_period;
                slept = 0;
            }
            if (slept < period_ms) continue;
            slept = 0;

            pthread_mutex_lock(&st->lock);
            uint8_t out = compute_output_byte(st);
            uint8_t last = st->last_setup;
            pthread_mutex_unlock(&st->lock);

            ssize_t n = send(st->client_fd, &out, 1, 0);
            if (n < 0) {
                if (errno == EINTR) continue;
                perror("[server] send (periodic)");
                g_stop = 1;
                break;
            }
            fprintf(stderr,
                    "[server] periodic -> sent output: 0x%02X (%u) (last_setup=0x%02X, period=%ums)\n",
                    out, out, last, period_ms);
        }
    }
    return NULL;
}

static int create_listen_socket(void)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("[server] socket");
        return -1;
    }

    int yes = 1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) != 0) {
        perror("[server] setsockopt(SO_REUSEADDR)");
        close(fd);
        return -1;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(LISTEN_PORT);
    if (inet_pton(AF_INET, LISTEN_ADDR, &addr.sin_addr) != 1) {
        fprintf(stderr, "[server] inet_pton failed for %s\n", LISTEN_ADDR);
        close(fd);
        return -1;
    }

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        perror("[server] bind");
        close(fd);
        return -1;
    }

    if (listen(fd, 1) != 0) {
        perror("[server] listen");
        close(fd);
        return -1;
    }

    fprintf(stderr, "[server] listening on %s:%d\n", LISTEN_ADDR, LISTEN_PORT);
    return fd;
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);

    int listen_fd = create_listen_socket();
    if (listen_fd < 0) return EXIT_FAILURE;

    fprintf(stderr, "[server] waiting for a client...\n");
    int client_fd = accept(listen_fd, NULL, NULL);
    if (client_fd < 0) {
        perror("[server] accept");
        close(listen_fd);
        return EXIT_FAILURE;
    }
    fprintf(stderr, "[server] client connected\n");

    shared_state_t st;
    memset(&st, 0, sizeof(st));
    st.client_fd = client_fd;
    pthread_mutex_init(&st.lock, NULL);
    pthread_cond_init(&st.cv, NULL);
    st.period_ms = 1000;

    pthread_t rx_tid;
    if (pthread_create(&rx_tid, NULL, rx_thread, &st) != 0) {
        perror("[server] pthread_create(rx_thread)");
        close(client_fd);
        close(listen_fd);
        return EXIT_FAILURE;
    }

    pthread_t tx_tid;
    if (pthread_create(&tx_tid, NULL, tx_periodic_thread, &st) != 0) {
        perror("[server] pthread_create(tx_periodic_thread)");
        g_stop = 1;
        shutdown(client_fd, SHUT_RDWR);
        close(client_fd);
        close(listen_fd);
        pthread_join(rx_tid, NULL);
        pthread_mutex_destroy(&st.lock);
        pthread_cond_destroy(&st.cv);
        return EXIT_FAILURE;
    }

    // ENTER loop: send one output byte per ENTER press.
    // We read full lines to avoid dealing with newline buffering.
    fprintf(stderr, "[server] press ENTER to send an output byte to the client...\n");
    fprintf(stderr, "[server] continuous mode placeholder: setup bit7 enables periodic output, bits0..6 set period in 100ms steps (e.g. 0x8A => 1s)\n");
    char line[256];
    while (!g_stop) {
        if (fgets(line, sizeof(line), stdin) == NULL) {
            if (errno == EINTR) continue;
            // EOF
            break;
        }

        pthread_mutex_lock(&st.lock);
        st.enter_press_count++;
        uint8_t out = compute_output_byte(&st);
        uint32_t cnt = st.enter_press_count;
        uint8_t last = st.last_setup;
        pthread_mutex_unlock(&st.lock);

        ssize_t n = send(client_fd, &out, 1, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("[server] send");
            break;
        }
        fprintf(stderr,
                "[server] ENTER #%u -> sent output: 0x%02X (%u) (last_setup=0x%02X)\n",
                cnt, out, out, last);
    }

    g_stop = 1;
    pthread_cond_broadcast(&st.cv);
    shutdown(client_fd, SHUT_RDWR);
    close(client_fd);
    close(listen_fd);

    pthread_join(rx_tid, NULL);
    pthread_join(tx_tid, NULL);
    pthread_mutex_destroy(&st.lock);
    pthread_cond_destroy(&st.cv);

    fprintf(stderr, "[server] stopped\n");
    return EXIT_SUCCESS;
}
