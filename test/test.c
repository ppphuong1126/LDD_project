
#define _GNU_SOURCE
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#define NUM_WRITERS 4
#define RECORD_SIZE 16
#define RECORDS_PER_WRITER 50

struct atomic_data {
    int id;
    int fd;
    int result;
};

void *atomic_writer(void *arg)
{
    struct atomic_data *data = arg;
    char record[RECORD_SIZE];

    for (int i = 0; i < RECORDS_PER_WRITER; i++) {
        memset(record, 'A' + data->id, sizeof(record));
        record[1] = i;

        ssize_t n = write(data->fd, record, sizeof(record));

        if (n != RECORD_SIZE) {
            data->result = -1;
            return NULL;
        }
    }

    data->result = 0;
    return NULL;
}
struct reader_data {
    int fd;
    char buf[100];
    ssize_t n;
};

struct writer_data {
    int fd;
    ssize_t n;
};

void *reader_thread(void *arg)
{
    struct reader_data *data = arg;
    data->n = read(data->fd, data->buf, sizeof(data->buf));
    return NULL;
}

void *writer_thread(void *arg)
{
    struct writer_data *data = arg;
    data->n = write(data->fd, "WAKEUP", 6);
    return NULL;
}
struct signal_data {
    int fd;
    ssize_t n;
    int err;
};

void signal_handler(int sig)
{
}

void *signal_reader(void *arg)
{
    struct signal_data *data = arg;
    char buf[100];

    data->n = read(data->fd, buf, sizeof(buf));
    data->err = errno;

    return NULL;
}
int run_functional_tests(void)
{
    int fd0, fd1, fd;
    char buf[100] = {0};
    char msg0[] = "DEVICE_ZERO";
    char msg1[] = "DEVICE_ONE";
    char fullbuf[4096];
    char clean[4096];
    ssize_t n;
    int fail = 0;

    fd0 = open("/dev/sbpipe0", O_RDWR);
    fd1 = open("/dev/sbpipe1", O_RDWR);

    if (fd0 < 0 || fd1 < 0) {
        perror("open");
        return 1;
    }

    printf("TC01: Independent devices\n");

    if (write(fd0, msg0, strlen(msg0)) != (ssize_t)strlen(msg0)) fail++;
    if (write(fd1, msg1, strlen(msg1)) != (ssize_t)strlen(msg1)) fail++;

    n = read(fd0, buf, sizeof(buf));

    if (n == (ssize_t)strlen(msg0) && memcmp(buf, msg0, (size_t)n) == 0)
        printf("PASS: sbpipe0 independent\n");
    else {
        printf("FAIL: sbpipe0\n");
        fail++;
    }

    memset(buf, 0, sizeof(buf));
    n = read(fd1, buf, sizeof(buf));

    if (n == (ssize_t)strlen(msg1) && memcmp(buf, msg1, (size_t)n) == 0)
        printf("PASS: sbpipe1 independent\n");
    else {
        printf("FAIL: sbpipe1\n");
        fail++;
    }

    printf("\nTC02: FIFO order\n");

    if (write(fd0, "ABC", 3) != 3) fail++;
    if (write(fd0, "DEF", 3) != 3) fail++;

    memset(buf, 0, sizeof(buf));
    n = read(fd0, buf, 6);

    if (n == 6 && memcmp(buf, "ABCDEF", 6) == 0)
        printf("PASS: FIFO order\n");
    else {
        printf("FAIL: FIFO order\n");
        fail++;
    }

    printf("\nTC03: O_NONBLOCK\n");

    fd = open("/dev/sbpipe0", O_RDONLY | O_NONBLOCK);

    if (fd < 0) {
        perror("open nonblock");
        fail++;
    } else {
        errno = 0;
        n = read(fd, buf, sizeof(buf));

        if (n == -1 && errno == EAGAIN)
            printf("PASS: read empty buffer returns EAGAIN\n");
        else {
            printf("FAIL: read empty buffer\n");
            fail++;
        }

        close(fd);
    }

    fd = open("/dev/sbpipe0", O_RDWR | O_NONBLOCK);

    if (fd < 0) {
        perror("open nonblock");
        fail++;
    } else {
        memset(fullbuf, 'A', sizeof(fullbuf));

        if (write(fd, fullbuf, sizeof(fullbuf)) != 4096) {
            printf("FAIL: fill buffer\n");
            fail++;
        } else {
            errno = 0;
            n = write(fd, "X", 1);

            if (n == -1 && errno == EAGAIN)
                printf("PASS: write full buffer returns EAGAIN\n");
            else {
                printf("FAIL: write full buffer\n");
                fail++;
            }

            n = read(fd, clean, sizeof(clean));

            if (n != 4096) {
                printf("FAIL: clean buffer\n");
                fail++;
            }
        }

        close(fd);
    }

    printf("\nTC04: Blocking read\n");

    struct reader_data rd = {
        .fd = fd1,
        .n = -1
    };

    pthread_t tid;

    if (pthread_create(&tid, NULL, reader_thread, &rd) != 0) {
        printf("FAIL: create reader thread\n");
        fail++;
    } else {
        sleep(1);

        if (write(fd1, "WAKEUP", 6) != 6) {
            printf("FAIL: write wakeup data\n");
            fail++;
        }

        pthread_join(tid, NULL);

        if (rd.n == 6 && memcmp(rd.buf, "WAKEUP", 6) == 0)
            printf("PASS: blocked reader wakes up and receives data\n");
        else {
            printf("FAIL: blocked reader\n");
            fail++;
        }
    }

printf("\nTC05: Blocking write\n");

fd = open("/dev/sbpipe1", O_RDWR);

if (fd < 0) {
    perror("open");
    fail++;
} else {
    memset(fullbuf, 'A', sizeof(fullbuf));

    if (write(fd, fullbuf, sizeof(fullbuf)) != 4096) {
        printf("FAIL: fill buffer\n");
        fail++;
    } else {
        struct writer_data wd = {
            .fd = fd,
            .n = -1
        };

        pthread_t wtid;

        if (pthread_create(&wtid, NULL, writer_thread, &wd) != 0) {
            printf("FAIL: create writer thread\n");
            fail++;
        } else {
            sleep(1);

            n = read(fd, buf, 100);

            if (n != 100) {
                printf("FAIL: read to free buffer space\n");
                fail++;
            } else {
                struct timespec ts;

                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_sec += 3;

                int ret = pthread_timedjoin_np(wtid, NULL, &ts);

                if (ret == ETIMEDOUT) {
                    printf("FAIL: blocked writer did not wake up\n");
                    fail++;
                    printf("TC05 stopped: writer thread is still blocked\n");
                    close(fd);
                    return fail;
                } else if (ret != 0) {
                    printf("FAIL: pthread_timedjoin_np error: %d\n", ret);
                    fail++;
                } else if (wd.n == 6) {
                    printf("PASS: blocked writer wakes up\n");

                    n = read(fd, clean, 3996);

                    if (n != 3996) {
                        printf("FAIL: drain remaining data\n");
                        fail++;
                    } else {
                        memset(buf, 0, sizeof(buf));
                        n = read(fd, buf, 6);

                        if (n == 6 && memcmp(buf, "WAKEUP", 6) == 0) {
                            printf("PASS: writer data is correct\n");
                        } else {
                            printf("FAIL: writer data\n");
                            fail++;
                        }
                    }
                } else {
                    printf("FAIL: writer did not write\n");
                    fail++;
                }
            }
        }
    }

    close(fd);
}
    printf("\nTC06: Invalid user pointer\n");

    errno = 0;
    n = write(fd1, NULL, 6);

    if (n == -1 && errno == EFAULT)
        printf("PASS: write invalid pointer returns EFAULT\n");
    else {
        printf("FAIL: write invalid pointer\n");
        fail++;
    }

    fd = open("/dev/sbpipe1", O_RDONLY | O_NONBLOCK);

    if (fd < 0) {
        perror("open");
        fail++;
    } else {
        errno = 0;
        n = read(fd, buf, sizeof(buf));

        if (n == -1 && errno == EAGAIN)
            printf("PASS: invalid write does not modify buffer\n");
        else {
            printf("FAIL: invalid write modified buffer\n");
            fail++;
        }

        close(fd);
    }

    if (write(fd1, "FAULT", 5) != 5) {
        printf("FAIL: prepare read test\n");
        fail++;
    } else {
        errno = 0;
        n = read(fd1, NULL, 5);

        if (n == -1 && errno == EFAULT)
            printf("PASS: read invalid pointer returns EFAULT\n");
        else {
            printf("FAIL: read invalid pointer\n");
            fail++;
        }

        memset(buf, 0, sizeof(buf));
        n = read(fd1, buf, 5);

        if (n == 5 && memcmp(buf, "FAULT", 5) == 0)
            printf("PASS: invalid read does not consume buffer data\n");
        else {
            printf("FAIL: invalid read consumed buffer data\n");
            fail++;
        }
    }
        printf("\nTC07: Poll\n");

    fd = open("/dev/sbpipe0", O_RDWR | O_NONBLOCK);

    if (fd < 0) {
        perror("open");
        fail++;
    } else {
        struct pollfd pfd = {
            .fd = fd,
            .events = POLLIN | POLLOUT
        };

        if (poll(&pfd, 1, 0) < 0) {
            printf("FAIL: poll empty buffer\n");
            fail++;
        } else if ((pfd.revents & POLLOUT) && !(pfd.revents & POLLIN)) {
            printf("PASS: empty buffer is writable\n");
        } else {
            printf("FAIL: empty buffer readiness\n");
            fail++;
        }

        if (write(fd, "POLL", 4) != 4) {
            printf("FAIL: prepare poll data\n");
            fail++;
        } else {
            pfd.revents = 0;

            if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN))
                printf("PASS: buffer with data is readable\n");
            else {
                printf("FAIL: readable event\n");
                fail++;
            }
        }

        char temp[4096];
        read(fd, temp, sizeof(temp));

        memset(fullbuf, 'A', sizeof(fullbuf));

        if (write(fd, fullbuf, sizeof(fullbuf)) != 4096) {
            printf("FAIL: fill buffer for poll\n");
            fail++;
        } else {
            pfd.revents = 0;

            if (poll(&pfd, 1, 0) >= 0 && !(pfd.revents & POLLOUT))
                printf("PASS: full buffer is not writable\n");
            else {
                printf("FAIL: full buffer readiness\n");
                fail++;
            }
        }

        read(fd, temp, sizeof(temp));
        close(fd);
    }
    printf("\nTC10: Atomic write\n");

    pthread_t atomic_threads[NUM_WRITERS];
    struct atomic_data atomic_args[NUM_WRITERS];

    int atomic_ok = 1;

    fd = open("/dev/sbpipe0", O_RDWR);

    if (fd < 0) {
        perror("open");
        fail++;
    } else {
        int created = 0;

    for (int i = 0; i < NUM_WRITERS; i++) {
        atomic_args[i].id = i;
        atomic_args[i].fd = fd;
        atomic_args[i].result = 0;

        if (pthread_create(&atomic_threads[i], NULL,
                        atomic_writer, &atomic_args[i]) != 0) {
            atomic_ok = 0;
            break;
        }

        created++;
    }

    for (int i = 0; i < created; i++) {
        pthread_join(atomic_threads[i], NULL);

        if (atomic_args[i].result != 0)
            atomic_ok = 0;
    }

    if (created != NUM_WRITERS)
        atomic_ok = 0;

    char records[NUM_WRITERS * RECORDS_PER_WRITER * RECORD_SIZE];

    ssize_t total = read(fd, records, sizeof(records));

    if (total != sizeof(records))
        atomic_ok = 0;

    int seen[NUM_WRITERS][RECORDS_PER_WRITER] = {0};

    if (atomic_ok) {
        for (int i = 0; i < total; i += RECORD_SIZE) {
            int id = records[i] - 'A';
            int seq = (unsigned char)records[i + 1];

            if (id < 0 || id >= NUM_WRITERS ||
                seq >= RECORDS_PER_WRITER ||
                seen[id][seq]) {
                atomic_ok = 0;
                break;
            }

            for (int j = 2; j < RECORD_SIZE; j++) {
                if (records[i + j] != 'A' + id) {
                    atomic_ok = 0;
                    break;
                }
            }

            if (!atomic_ok)
                break;

            seen[id][seq] = 1;
        }
    }

    if (atomic_ok) {
        for (int i = 0; i < NUM_WRITERS; i++) {
            for (int j = 0; j < RECORDS_PER_WRITER; j++) {
                if (!seen[i][j])
                    atomic_ok = 0;
            }
        }
    }

    if (atomic_ok)
        printf("PASS: concurrent writes are atomic\n");
    else {
        printf("FAIL: atomic write\n");
        fail++;
    }

    close(fd);
}
printf("\nTC11: Signal interruption\n");

struct sigaction sa;
memset(&sa, 0, sizeof(sa));
sa.sa_handler = signal_handler;
sigemptyset(&sa.sa_mask);
sigaction(SIGUSR1, &sa, NULL);

struct signal_data signal_args;
pthread_t signal_thread;

int writer_fd = open("/dev/sbpipe0", O_WRONLY);
int reader_fd = open("/dev/sbpipe0", O_RDONLY);

if (writer_fd < 0 || reader_fd < 0) {
    perror("open");
    fail++;
} else {
    signal_args.fd = reader_fd;
    signal_args.n = 0;
    signal_args.err = 0;

    if (pthread_create(&signal_thread, NULL,
                       signal_reader, &signal_args) != 0) {
        printf("FAIL: create reader thread\n");
        fail++;
    } else {
        sleep(1);

        int kill_ret = pthread_kill(signal_thread, SIGUSR1);

        if (kill_ret != 0) {
            printf("FAIL: pthread_kill error: %d\n", kill_ret);
            fail++;
        } else {
            struct timespec ts;

            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += 3;

            int ret = pthread_timedjoin_np(signal_thread, NULL, &ts);

            if (ret == ETIMEDOUT) {
                printf("FAIL: read was not interrupted by signal\n");
                fail++;
                printf("TC11 stopped: reader thread is still blocked\n");
                close(reader_fd);
                close(writer_fd);
                return fail;
            } else if (ret != 0) {
                printf("FAIL: pthread_timedjoin_np error: %d\n", ret);
                fail++;
            } else if (signal_args.n == -1 &&
                       signal_args.err == EINTR) {
                printf("PASS: blocked read interrupted by signal\n");
            } else {
                printf("FAIL: signal interruption\n");
                fail++;
            }
        }
    }

    close(reader_fd);
    close(writer_fd);
}
    close(fd0);
    close(fd1);

    printf("\nTC08: EOF\n");

    fd = open("/dev/sbpipe0", O_RDONLY);

    if (fd < 0) {
        perror("open");
        fail++;
    } else {
        n = read(fd, buf, sizeof(buf));

        if (n == 0)
            printf("PASS: read returns EOF without writers\n");
        else {
            printf("FAIL: EOF\n");
            fail++;
        }

        close(fd);
    }

    printf("\nTC09: lseek\n");

    fd = open("/dev/sbpipe0", O_RDWR);

    if (fd < 0) {
        perror("open");
        fail++;
    } else {
        errno = 0;
        off_t pos = lseek(fd, 0, SEEK_SET);

        if (pos == -1 && errno == ESPIPE)
            printf("PASS: lseek returns ESPIPE\n");
        else {
            printf("FAIL: lseek\n");
            fail++;
        }

        close(fd);
    }

    printf("\nResult: %s (%d failures)\n",
        fail == 0 ? "PASS" : "FAIL", fail);

    return fail ? 1 : 0;
}