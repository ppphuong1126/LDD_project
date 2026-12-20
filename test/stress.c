
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>

#define NUM_THREADS 4
#define RECORD_SIZE 16
#define MAX_RECORDS 4000000
#define TEST_DURATION 60

struct thread_data {
    int id;
    int fd;
    uint32_t count;
};

static unsigned char *seen;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int error_flag = 0;

static double elapsed_time(struct timespec start, struct timespec now)
{
    return (now.tv_sec - start.tv_sec) +
           (now.tv_nsec - start.tv_nsec) / 1000000000.0;
}

static void make_record(char *record, int id, uint32_t seq)
{
    record[0] = 'A' + id;
    memcpy(record + 1, &seq, sizeof(seq));

    for (int i = 5; i < RECORD_SIZE; i++)
        record[i] = (unsigned char)(id * 31 + seq + i);
}

static int check_record(char *record)
{
    int id = record[0] - 'A';
    uint32_t seq;

    if (id < 0 || id >= NUM_THREADS)
        return -1;

    memcpy(&seq, record + 1, sizeof(seq));

    if (seq >= MAX_RECORDS)
        return -1;

    for (int i = 5; i < RECORD_SIZE; i++) {
        if ((unsigned char)record[i] !=
            (unsigned char)(id * 31 + seq + i))
            return -1;
    }

    pthread_mutex_lock(&lock);

    if (seen[id * MAX_RECORDS + seq]) {
        error_flag = 1;
    } else {
        seen[id * MAX_RECORDS + seq] = 1;
    }

    pthread_mutex_unlock(&lock);

    return 0;
}

static void set_error(void)
{
    pthread_mutex_lock(&lock);
    error_flag = 1;
    pthread_mutex_unlock(&lock);
}

static void *writer_thread(void *arg)
{
    struct thread_data *data = arg;
    char record[RECORD_SIZE];
    struct timespec start, now;

    clock_gettime(CLOCK_MONOTONIC, &start);

    for (uint32_t i = 0; i < MAX_RECORDS; i++) {
        clock_gettime(CLOCK_MONOTONIC, &now);

        if (elapsed_time(start, now) >= TEST_DURATION)
            break;

        make_record(record, data->id, i);

        ssize_t n = write(data->fd, record, RECORD_SIZE);

        if (n != RECORD_SIZE) {
            set_error();
            break;
        }

        data->count++;
    }

    close(data->fd);
    data->fd = -1;

    return NULL;
}

static void *reader_thread(void *arg)
{
    (void)arg;

    char record[RECORD_SIZE];
    int fd = open("/dev/sbpipe0", O_RDONLY);

    if (fd < 0) {
        set_error();
        return NULL;
    }

    while (1) {
        ssize_t n = read(fd, record, RECORD_SIZE);

        if (n == 0)
            break;

        if (n < 0) {
            if (errno == EINTR)
                continue;

            set_error();
            break;
        }

        if (n != RECORD_SIZE) {
            set_error();
            break;
        }

        if (check_record(record) != 0) {
            set_error();
            break;
        }
    }

    close(fd);
    return NULL;
}

int run_stress_test(void)
{
    pthread_t writers[NUM_THREADS];
    pthread_t readers[NUM_THREADS];

    struct thread_data writer_data[NUM_THREADS];

    struct timespec start, end;

    int writer_fds[NUM_THREADS];
    int created_writers = 0;
    int created_readers = 0;
    int opened_writers = 0;

    uint64_t total_written = 0;
    uint64_t total_read = 0;

    seen = calloc(NUM_THREADS * MAX_RECORDS, sizeof(unsigned char));

    if (!seen) {
        perror("calloc");
        return 1;
    }

    printf("TC13: Stress test\n");
    printf("Starting 4 readers and 4 writers for at least 60 seconds...\n");
    fflush(stdout);

    for (int i = 0; i < NUM_THREADS; i++)
        writer_fds[i] = -1;

    for (int i = 0; i < NUM_THREADS; i++) {
        writer_fds[i] = open("/dev/sbpipe0", O_WRONLY);

        if (writer_fds[i] < 0) {
            perror("open writer");
            goto cleanup;
        }

        opened_writers++;
    }

    clock_gettime(CLOCK_MONOTONIC, &start);

    for (int i = 0; i < NUM_THREADS; i++) {
        if (pthread_create(&readers[i], NULL,
                           reader_thread, NULL) != 0) {
            fprintf(stderr, "Cannot create reader thread\n");
            goto cleanup;
        }

        created_readers++;
    }

    for (int i = 0; i < NUM_THREADS; i++) {
        writer_data[i].id = i;
        writer_data[i].fd = writer_fds[i];
        writer_data[i].count = 0;

        if (pthread_create(&writers[i], NULL,
                           writer_thread, &writer_data[i]) != 0) {
            fprintf(stderr, "Cannot create writer thread\n");
            close(writer_fds[i]);
            writer_fds[i] = -1;
            goto cleanup;
        }

        writer_fds[i] = -1;
        created_writers++;
    }

    for (int i = 0; i < created_writers; i++)
        pthread_join(writers[i], NULL);

    for (int i = 0; i < created_readers; i++)
        pthread_join(readers[i], NULL);

    clock_gettime(CLOCK_MONOTONIC, &end);

    for (int i = 0; i < created_writers; i++)
        total_written += writer_data[i].count;

    for (int i = 0; i < created_writers; i++) {
        for (uint32_t j = 0; j < writer_data[i].count; j++) {
            if (seen[i * MAX_RECORDS + j])
                total_read++;
            else
                set_error();
        }
    }

    printf("Duration: %.2f seconds\n", elapsed_time(start, end));
    printf("Writers: %d\n", created_writers);
    printf("Readers: %d\n", created_readers);
    printf("Total written: %llu\n",
           (unsigned long long)total_written);
    printf("Total verified: %llu\n",
           (unsigned long long)total_read);

    if (created_writers != NUM_THREADS ||
        created_readers != NUM_THREADS ||
        elapsed_time(start, end) < TEST_DURATION ||
        total_written != total_read ||
        error_flag) {
        printf("FAIL: stress test\n");
        free(seen);
        return 1;
    }

    printf("PASS: stress test\n");

    free(seen);
    return 0;

cleanup:
    for (int i = 0; i < NUM_THREADS; i++) {
        if (writer_fds[i] >= 0)
            close(writer_fds[i]);
    }

    for (int i = 0; i < created_writers; i++)
        pthread_join(writers[i], NULL);

    for (int i = 0; i < created_readers; i++)
        pthread_join(readers[i], NULL);

    free(seen);
    printf("FAIL: could not start all threads\n");
    return 1;
}
