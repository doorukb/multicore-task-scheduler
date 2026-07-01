/*
 * test_scheduler.c
 * ----------------
 * Unit and integration tests for the Simulated Parallel Processing project.
 * Tests cover: bit extraction, message formatting/parsing, pipe mechanics,
 * fork-based communication, signal handling, idle-core selection, argument
 * validation, and end-to-end task cycles.
 *
 * HOW TO COMPILE AND RUN (from your project root):
 *   gcc -DTESTING test_scheduler.c src/scheduler.c -I include -o test_scheduler
 *   ./test_scheduler
 *
 * REQUIREMENT: Wrap main() in scheduler.c with #ifndef TESTING / #endif
 *   so the linker doesn't see two main() definitions.
 *
 * Each group of tests is separated by a header comment.
 * Run all tests and a summary is printed at the end.
 */

/* Must precede every system header below: see the matching comment in
 * include/scheduler.h for why (-std=c11 hides POSIX APIs like sigaction()
 * and siginfo_t without this, and defining it only in scheduler.h doesn't
 * help once signal.h etc. have already been included without it once). */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>

#include "../include/scheduler.h"

/* =========================================================================
 * Minimal Test Framework
 * =========================================================================
 * TEST_ASSERT(condition, description)
 *   - Increments pass or fail counter
 *   - Prints PASS or FAIL with the description
 * GROUP(name)
 *   - Prints a section header for readability
 * ========================================================================= */

static int tests_run = 0;
static int tests_passed = 0;
static int tests_failed = 0;

#define TEST_ASSERT(condition, msg)                            \
    do                                                         \
    {                                                          \
        tests_run++;                                           \
        if (condition)                                         \
        {                                                      \
            tests_passed++;                                    \
            printf("  [PASS] %s\n", msg);                      \
        }                                                      \
        else                                                   \
        {                                                      \
            tests_failed++;                                    \
            printf("  [FAIL] %s  (line %d)\n", msg, __LINE__); \
        }                                                      \
    } while (0)

#define GROUP(name) \
    printf("\n=== %s ===\n", name)

/* =========================================================================
 * Helpers used only inside the test file
 * ========================================================================= */

/* Calls kill() and returns whether it succeeded (used in signal tests). */
static int signal_sent_successfully(pid_t pid, int sig)
{
    return kill(pid, sig) == 0;
}

/* =========================================================================
 * GROUP 1 — extract_bits: Basic Correctness
 *
 * Tests the core computation function extract_bits(task_id, n).
 * Expected behavior: return the rightmost n bits of task_id,
 * i.e., task_id & ((1 << n) - 1).
 * ========================================================================= */
void test_extract_bits_basic(void)
{
    GROUP("extract_bits — Basic Correctness");

    /* Test 1: task_id=0, any n should return 0 */
    TEST_ASSERT(extract_bits(0, 1) == 0,
                "extract_bits(0, 1) == 0");

    /* Test 2: task_id=0, n=4 still 0 */
    TEST_ASSERT(extract_bits(0, 4) == 0,
                "extract_bits(0, 4) == 0");

    /* Test 3: task_id=1 (binary 1), n=1 -> 1 */
    TEST_ASSERT(extract_bits(1, 1) == 1,
                "extract_bits(1, 1) == 1");

    /* Test 4: task_id=2 (binary 10), n=1 -> 0 (only rightmost bit) */
    TEST_ASSERT(extract_bits(2, 1) == 0,
                "extract_bits(2, 1) == 0  [rightmost bit of 2 is 0]");

    /* Test 5: task_id=3 (binary 11), n=2 -> 3 */
    TEST_ASSERT(extract_bits(3, 2) == 3,
                "extract_bits(3, 2) == 3");

    /* Test 6: task_id=5 (binary 101), n=2 -> 1 (rightmost 2 bits = 01) */
    TEST_ASSERT(extract_bits(5, 2) == 1,
                "extract_bits(5, 2) == 1  [binary 101 rightmost 2 = 01]");

    /* Test 7: task_id=7 (binary 111), n=3 -> 7 (all bits) */
    TEST_ASSERT(extract_bits(7, 3) == 7,
                "extract_bits(7, 3) == 7  [all 3 bits set]");

    /* Test 8: task_id=13 (binary 1101), n=2 -> 1 (rightmost 2 = 01) */
    TEST_ASSERT(extract_bits(13, 2) == 1,
                "extract_bits(13, 2) == 1  [1101 rightmost 2 = 01]");

    /* Test 9: task_id=13 (binary 1101), n=3 -> 5 (rightmost 3 = 101) */
    TEST_ASSERT(extract_bits(13, 3) == 5,
                "extract_bits(13, 3) == 5  [1101 rightmost 3 = 101]");

    /* Test 10: task_id=255 (all 8 bits set), n=8 -> 255 */
    TEST_ASSERT(extract_bits(255, 8) == 255,
                "extract_bits(255, 8) == 255  [all 8 bits]");
}

/* =========================================================================
 * GROUP 2 — extract_bits: Edge Cases and Larger Values
 * ========================================================================= */
void test_extract_bits_edge(void)
{
    GROUP("extract_bits — Edge Cases and Larger Values");

    /* Test 11: task_id=256 (binary 100000000), n=8 -> 0 (upper bit not included) */
    TEST_ASSERT(extract_bits(256, 8) == 0,
                "extract_bits(256, 8) == 0  [bit 8 not in rightmost 8]");

    /* Test 12: task_id=257 (binary 100000001), n=1 -> 1 */
    TEST_ASSERT(extract_bits(257, 1) == 1,
                "extract_bits(257, 1) == 1  [rightmost bit of 257]");

    /* Test 13: task_id=15 (binary 1111), n=4 -> 15 */
    TEST_ASSERT(extract_bits(15, 4) == 15,
                "extract_bits(15, 4) == 15  [all four bits]");

    /* Test 14: task_id=16 (binary 10000), n=4 -> 0 */
    TEST_ASSERT(extract_bits(16, 4) == 0,
                "extract_bits(16, 4) == 0  [rightmost 4 of 10000 = 0000]");

    /* Test 15: task_id=29 (binary 11101), n=3 -> 5 (rightmost 3 = 101) */
    TEST_ASSERT(extract_bits(29, 3) == 5,
                "extract_bits(29, 3) == 5  [11101 rightmost 3 = 101]");

    /* Test 16: n=1 on odd number always returns 1 */
    TEST_ASSERT(extract_bits(99, 1) == 1,
                "extract_bits(99, 1) == 1  [99 is odd, rightmost bit is 1]");

    /* Test 17: n=1 on even number always returns 0 */
    TEST_ASSERT(extract_bits(100, 1) == 0,
                "extract_bits(100, 1) == 0  [100 is even, rightmost bit is 0]");

    /* Test 18: Power of 2 task_id=8 (1000), n=3 -> 0 */
    TEST_ASSERT(extract_bits(8, 3) == 0,
                "extract_bits(8, 3) == 0  [1000 rightmost 3 = 000]");

    /* Test 19: Masking beyond actual bits: task_id=3, n=5 -> 3 */
    TEST_ASSERT(extract_bits(3, 5) == 3,
                "extract_bits(3, 5) == 3  [n larger than bit-width of value]");

    /* Test 20: task_id=1000, n=4 -> 1000 & 15 = 8 (1000 binary = ...1000) */
    TEST_ASSERT(extract_bits(1000, 4) == 8,
                "extract_bits(1000, 4) == 8  [1000 in decimal, rightmost 4 bits]");
}

/* =========================================================================
 * GROUP 3 — format_task_message: String Formatting
 *
 * Tests that the task message is correctly formatted as "task_id_n".
 * ========================================================================= */
void test_format_task_message(void)
{
    GROUP("format_task_message — String Formatting");

    char buf[64];

    /* Test 21: Simple case, both single digits */
    format_task_message(buf, sizeof(buf), 0, 1, 0);
    TEST_ASSERT(strcmp(buf, "0_1_0") == 0,
                "format_task_message(0, 1) == \"0_1_0\"");

    /* Test 22: task_id=5, n=3 */
    format_task_message(buf, sizeof(buf), 5, 3, 0);
    TEST_ASSERT(strcmp(buf, "5_3_0") == 0,
                "format_task_message(5, 3) == \"5_3_0\"");

    /* Test 23: Two-digit task_id */
    format_task_message(buf, sizeof(buf), 29, 4, 0);
    TEST_ASSERT(strcmp(buf, "29_4_0") == 0,
                "format_task_message(29, 4) == \"29_4_0\"");

    /* Test 24: Three-digit task_id */
    format_task_message(buf, sizeof(buf), 100, 2, 0);
    TEST_ASSERT(strcmp(buf, "100_2_0") == 0,
                "format_task_message(100, 2) == \"100_2_0\"");

    /* Test 25: Two-digit n */
    format_task_message(buf, sizeof(buf), 3, 16, 0);
    TEST_ASSERT(strcmp(buf, "3_16_0") == 0,
                "format_task_message(3, 16) == \"3_16_0\"");

    /* Test 26: Resulting string contains exactly one underscore */
    format_task_message(buf, sizeof(buf), 7, 5, 0);
    int underscore_count = 0;
    for (int i = 0; buf[i] != '\0'; i++)
    {
        if (buf[i] == '_')
            underscore_count++;
    }
    TEST_ASSERT(underscore_count == 2,
                "format_task_message result contains exactly two underscores");

    /* Test 27: Result is null-terminated (strlen works without crash) */
    format_task_message(buf, sizeof(buf), 42, 7, 0);
    TEST_ASSERT(strlen(buf) > 0,
                "format_task_message result is non-empty and null-terminated");

    /* Test 28: Large task_id */
    format_task_message(buf, sizeof(buf), 9999, 1, 0);
    TEST_ASSERT(strcmp(buf, "9999_1_0") == 0,
                "format_task_message(9999, 1) == \"9999_1_0\"");

    /* Test 29: task_id=0, n=32 */
    format_task_message(buf, sizeof(buf), 0, 32, 0);
    TEST_ASSERT(strcmp(buf, "0_32_0") == 0,
                "format_task_message(0, 32) == \"0_32_0\"");

    /* Test 30: Output starts with the task_id digits */
    format_task_message(buf, sizeof(buf), 15, 2, 0);
    TEST_ASSERT(buf[0] == '1' && buf[1] == '5',
                "format_task_message(15, 2) starts with '15'");
}

/* =========================================================================
 * GROUP 4 — parse_task_message: String Parsing
 *
 * Tests that parse_task_message correctly extracts task_id and n from
 * a "task_id_n" formatted string.
 * ========================================================================= */
void test_parse_task_message(void)
{
    GROUP("parse_task_message — String Parsing");

    int task_id, n, dummy_type = 0;

    /* Test 31: Parse "0_1" */
    parse_task_message("0_1", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 0 && n == 1,
                "parse_task_message(\"0_1\") -> task_id=0, n=1");

    /* Test 32: Parse "5_3" */
    parse_task_message("5_3", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 5 && n == 3,
                "parse_task_message(\"5_3\") -> task_id=5, n=3");

    /* Test 33: Parse two-digit task_id "29_4" */
    parse_task_message("29_4", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 29 && n == 4,
                "parse_task_message(\"29_4\") -> task_id=29, n=4");

    /* Test 34: Parse three-digit task_id "100_2" */
    parse_task_message("100_2", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 100 && n == 2,
                "parse_task_message(\"100_2\") -> task_id=100, n=2");

    /* Test 35: Parse two-digit n "3_16" */
    parse_task_message("3_16", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 3 && n == 16,
                "parse_task_message(\"3_16\") -> task_id=3, n=16");

    /* Test 36: task_id component is correct (not swapped with n) */
    parse_task_message("9_2", &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 9,
                "parse_task_message(\"9_2\") -> task_id is 9, not 2");

    /* Test 37: n component is correct (not swapped with task_id) */
    parse_task_message("9_2", &task_id, &n, &dummy_type);
    TEST_ASSERT(n == 2,
                "parse_task_message(\"9_2\") -> n is 2, not 9");

    /* Test 38: Round-trip with format — task_id=42, n=7 */
    char buf[64];
    format_task_message(buf, sizeof(buf), 42, 7, 0);
    parse_task_message(buf, &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 42 && n == 7,
                "Round-trip format then parse: task_id=42, n=7 survives intact");

    /* Test 39: Round-trip with format — task_id=0, n=1 */
    format_task_message(buf, sizeof(buf), 0, 1, 0);
    parse_task_message(buf, &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 0 && n == 1,
                "Round-trip format then parse: task_id=0, n=1 survives intact");

    /* Test 40: Round-trip with large values — task_id=9999, n=32 */
    format_task_message(buf, sizeof(buf), 9999, 32, 0);
    parse_task_message(buf, &task_id, &n, &dummy_type);
    TEST_ASSERT(task_id == 9999 && n == 32,
                "Round-trip format then parse: task_id=9999, n=32 survives intact");
}

/* =========================================================================
 * GROUP 5 — find_idle_core: Idle Core Selection Logic
 *
 * Tests that find_idle_core() correctly searches the global idle array
 * and returns the index of the first idle core, or -1 if all are busy.
 * This group directly manipulates the global core_is_idle[] array.
 * ========================================================================= */
void test_find_idle_core(void)
{
    GROUP("find_idle_core — Idle Core Selection");

    NUM_CORES = 3;
    isCoreIdle = malloc(3 * sizeof(int));

    /* Test 41: All cores idle -> should return 0 (linear search picks first) */
    core_is_idle[0] = 1;
    core_is_idle[1] = 1;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 0,
                "find_idle_core() == 0 when all cores idle");

    /* Test 42: Core 0 busy, cores 1 and 2 idle -> should return 1 */
    core_is_idle[0] = 0;
    core_is_idle[1] = 1;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 1,
                "find_idle_core() == 1 when core 0 busy");

    /* Test 43: Cores 0 and 1 busy, core 2 idle -> should return 2 */
    core_is_idle[0] = 0;
    core_is_idle[1] = 0;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 2,
                "find_idle_core() == 2 when cores 0 and 1 busy");

    /* Test 44: All cores busy -> should return -1 */
    core_is_idle[0] = 0;
    core_is_idle[1] = 0;
    core_is_idle[2] = 0;
    TEST_ASSERT(find_idle_core() == -1,
                "find_idle_core() == -1 when all cores busy");

    /* Test 45: Only core 0 idle, rest busy -> returns 0 */
    core_is_idle[0] = 1;
    core_is_idle[1] = 0;
    core_is_idle[2] = 0;
    TEST_ASSERT(find_idle_core() == 0,
                "find_idle_core() == 0 when only core 0 is idle");

    /* Test 46: Only core 2 idle -> returns 2 */
    core_is_idle[0] = 0;
    core_is_idle[1] = 0;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 2,
                "find_idle_core() == 2 when only core 2 is idle");

    /* Test 47: Mark core 0 idle after being busy -> now returns 0 again */
    core_is_idle[0] = 0;
    core_is_idle[1] = 0;
    core_is_idle[2] = 0;
    core_is_idle[0] = 1;
    TEST_ASSERT(find_idle_core() == 0,
                "find_idle_core() picks up newly-idled core 0");

    /* Test 48: Linear search: cores 1 and 2 idle -> still picks 1 first */
    core_is_idle[0] = 0;
    core_is_idle[1] = 1;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 1,
                "find_idle_core() returns first (lowest index) idle core");

    /* Test 49: Alternating busy/idle pattern 0=idle,1=busy,2=idle -> returns 0 */
    core_is_idle[0] = 1;
    core_is_idle[1] = 0;
    core_is_idle[2] = 1;
    TEST_ASSERT(find_idle_core() == 0,
                "find_idle_core() alternating pattern: returns core 0");

    /* Test 50: After resetting all to idle, returns 0 consistently */
    core_is_idle[0] = 1;
    core_is_idle[1] = 1;
    core_is_idle[2] = 1;
    int result = find_idle_core();
    TEST_ASSERT(result == 0,
                "find_idle_core() after full reset always returns core 0");

    free(isCoreIdle);
    isCoreIdle = NULL;
}

/* =========================================================================
 * GROUP 6 — Pipe Mechanics: Creation, Read, Write, EOF
 *
 * Tests the fundamental pipe syscall behaviors that your program relies on.
 * These tests do NOT call scheduler functions — they test the OS primitives
 * directly so you understand what your scheduler is built on top of.
 * ========================================================================= */
void test_pipe_mechanics(void)
{
    GROUP("Pipe Mechanics — Creation, Read, Write, EOF");

    int fd[2];
    int dummy_type = 0;

    /* Test 51: pipe() returns 0 on success */
    TEST_ASSERT(pipe(fd) == 0,
                "pipe() returns 0 on success");
    close(fd[0]);
    close(fd[1]);

    /* Test 52: Both file descriptors are valid (non-negative) */
    pipe(fd);
    TEST_ASSERT(fd[0] >= 0 && fd[1] >= 0,
                "pipe() gives valid (non-negative) file descriptors");
    close(fd[0]);
    close(fd[1]);

    /* Test 53: Read end and write end are distinct fds */
    pipe(fd);
    TEST_ASSERT(fd[0] != fd[1],
                "pipe() read end and write end are distinct fds");
    close(fd[0]);
    close(fd[1]);

    /* Test 54: Write a string, read it back correctly */
    pipe(fd);
    char msg[] = "hello";
    write(fd[1], msg, strlen(msg) + 1);
    char buf[32] = {0};
    read(fd[0], buf, sizeof(buf));
    TEST_ASSERT(strcmp(buf, "hello") == 0,
                "Write then read string through pipe gives back same string");
    close(fd[0]);
    close(fd[1]);

    /* Test 55: Write and read an integer through a pipe */
    pipe(fd);
    int val = 42;
    write(fd[1], &val, sizeof(int));
    int out = 0;
    read(fd[0], &out, sizeof(int));
    TEST_ASSERT(out == 42,
                "Write then read integer through pipe gives back same value");
    close(fd[0]);
    close(fd[1]);

    /* Test 56: read() returns 0 (EOF) when write end is closed and pipe is empty */
    pipe(fd);
    close(fd[1]); /* close write end immediately */
    char tmp[8];
    ssize_t n = read(fd[0], tmp, sizeof(tmp));
    TEST_ASSERT(n == 0,
                "read() returns 0 (EOF) when write end is closed and pipe empty");
    close(fd[0]);

    /* Test 57: Multiple sequential writes, reads come back in order (FIFO) */
    pipe(fd);
    int a = 1, b = 2, c = 3;
    write(fd[1], &a, sizeof(int));
    write(fd[1], &b, sizeof(int));
    write(fd[1], &c, sizeof(int));
    int ra, rb, rc;
    read(fd[0], &ra, sizeof(int));
    read(fd[0], &rb, sizeof(int));
    read(fd[0], &rc, sizeof(int));
    TEST_ASSERT(ra == 1 && rb == 2 && rc == 3,
                "Pipe is FIFO: three sequential writes come back in order");
    close(fd[0]);
    close(fd[1]);

    /* Test 58: Write then close write end, read gives data then returns 0 */
    pipe(fd);
    int sentinel = 99;
    write(fd[1], &sentinel, sizeof(int));
    close(fd[1]);
    int rval = 0;
    read(fd[0], &rval, sizeof(int));
    ssize_t eof = read(fd[0], &rval, sizeof(int));
    TEST_ASSERT(rval == 99 || eof == 0,
                "Data readable before EOF after write end is closed");
    close(fd[0]);

    /* Test 59: Task message string round-trips correctly through a pipe */
    pipe(fd);
    char send_buf[64];
    format_task_message(send_buf, sizeof(send_buf), 7, 3, 0);
    write(fd[1], send_buf, strlen(send_buf) + 1);
    char recv_buf[64] = {0};
    read(fd[0], recv_buf, sizeof(recv_buf));
    int tid, nbits;
    parse_task_message(recv_buf, &tid, &nbits, &dummy_type);
    TEST_ASSERT(tid == 7 && nbits == 3,
                "Task message round-trips through pipe: task_id=7, n=3 preserved");
    close(fd[0]);
    close(fd[1]);

    /* Test 60: Writing 0 bytes does not block or cause error */
    pipe(fd);
    ssize_t written = write(fd[1], "", 0);
    TEST_ASSERT(written == 0,
                "write() of 0 bytes returns 0 without error");
    close(fd[0]);
    close(fd[1]);
}

/* =========================================================================
 * GROUP 7 — Fork + Pipe: Parent/Child Communication
 *
 * Tests bidirectional communication between parent and child via two pipes,
 * mirroring the exact structure your scheduler uses per core.
 * ========================================================================= */
void test_fork_pipe_communication(void)
{
    GROUP("Fork + Pipe — Parent/Child Communication");

    int dummy_type = 0;

    /* Test 61: Child writes integer, parent reads it */
    {
        int fd[2];
        pipe(fd);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(fd[0]);
            int result = 55;
            write(fd[1], &result, sizeof(int));
            close(fd[1]);
            exit(0);
        }
        else
        {
            close(fd[1]);
            int received = 0;
            read(fd[0], &received, sizeof(int));
            close(fd[0]);
            waitpid(pid, NULL, 0);
            TEST_ASSERT(received == 55,
                        "Child writes 55, parent reads 55 through pipe");
        }
    }

    /* Test 62: Parent writes task message, child reads and parses it */
    {
        int fd[2];
        pipe(fd);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(fd[1]);
            char buf[64] = {0};
            read(fd[0], buf, sizeof(buf));
            int tid, n;
            parse_task_message(buf, &tid, &n, &dummy_type);
            close(fd[0]);
            exit(tid * 10 + n); /* encode answer in exit code */
        }
        else
        {
            close(fd[0]);
            char buf[64];
            format_task_message(buf, sizeof(buf), 3, 2, 0);
            write(fd[1], buf, strlen(buf) + 1);
            close(fd[1]);
            int status;
            waitpid(pid, &status, 0);
            int code = WEXITSTATUS(status);
            TEST_ASSERT(code == 32, /* 3*10 + 2 = 32 */
                        "Parent writes task '3_2', child parses: task_id=3, n=2");
        }
    }

    /* Test 63: Bidirectional — parent sends task, child processes and returns result */
    {
        int to_child[2], from_child[2];
        pipe(to_child);
        pipe(from_child);
        pid_t pid = fork();
        if (pid == 0)
        {
            /* child */
            close(to_child[1]);
            close(from_child[0]);
            char buf[64] = {0};
            read(to_child[0], buf, sizeof(buf));
            int tid, n;
            parse_task_message(buf, &tid, &n, &dummy_type);
            int result = extract_bits(tid, n);
            write(from_child[1], &result, sizeof(int));
            close(to_child[0]);
            close(from_child[1]);
            exit(0);
        }
        else
        {
            /* parent */
            close(to_child[0]);
            close(from_child[1]);
            char buf[64];
            format_task_message(buf, sizeof(buf), 13, 3, 0); /* expect 5 */
            write(to_child[1], buf, strlen(buf) + 1);
            close(to_child[1]);
            int result = 0;
            read(from_child[0], &result, sizeof(int));
            close(from_child[0]);
            waitpid(pid, NULL, 0);
            TEST_ASSERT(result == 5,
                        "Full cycle: task_id=13 n=3, child computes extract_bits -> 5");
        }
    }

    /* Test 64: Child exits with 0 status after writing result */
    {
        int fd[2];
        pipe(fd);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(fd[0]);
            int r = 7;
            write(fd[1], &r, sizeof(int));
            close(fd[1]);
            exit(0);
        }
        else
        {
            close(fd[1]);
            int val = 0;
            read(fd[0], &val, sizeof(int));
            close(fd[0]);
            int status;
            waitpid(pid, &status, 0);
            TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 0,
                        "Child exits cleanly with status 0 after writing to pipe");
        }
    }

    /* Test 65: Child detects pipe close (read returns 0) and exits cleanly */
    {
        int fd[2];
        pipe(fd);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(fd[1]);
            char buf[8];
            ssize_t n = read(fd[0], buf, sizeof(buf));
            close(fd[0]);
            exit(n == 0 ? 42 : 1); /* exit 42 if read() returned 0 */
        }
        else
        {
            close(fd[0]);
            close(fd[1]); /* close write end immediately -> child gets EOF */
            int status;
            waitpid(pid, &status, 0);
            TEST_ASSERT(WIFEXITED(status) && WEXITSTATUS(status) == 42,
                        "Child detects pipe EOF (read returns 0) when write end closed");
        }
    }

    /* Test 66: Three children each receive a distinct task and return correct result */
    {
        int to[3][2], from[3][2];
        pid_t pids[3];
        for (int i = 0; i < 3; i++)
        {
            pipe(to[i]);
            pipe(from[i]);
        }
        for (int i = 0; i < 3; i++)
        {
            pids[i] = fork();
            if (pids[i] == 0)
            {
                /* close other cores' pipes */
                for (int j = 0; j < 3; j++)
                {
                    if (j != i)
                    {
                        close(to[j][0]);
                        close(to[j][1]);
                        close(from[j][0]);
                        close(from[j][1]);
                    }
                }
                close(to[i][1]);
                close(from[i][0]);
                char buf[64] = {0};
                read(to[i][0], buf, sizeof(buf));
                int tid, n;
                parse_task_message(buf, &tid, &n, &dummy_type);
                int result = extract_bits(tid, n);
                write(from[i][1], &result, sizeof(int));
                close(to[i][0]);
                close(from[i][1]);
                exit(0);
            }
        }
        /* Parent: send task i to child i */
        int expected[3];
        for (int i = 0; i < 3; i++)
        {
            close(to[i][0]);
            close(from[i][1]);
        }
        /* task 0: task_id=5, n=2 -> 1 */
        /* task 1: task_id=7, n=3 -> 7 */
        /* task 2: task_id=13, n=2 -> 1 */
        int task_ids[] = {5, 7, 13};
        int ns[] = {2, 3, 2};
        expected[0] = extract_bits(5, 2);
        expected[1] = extract_bits(7, 3);
        expected[2] = extract_bits(13, 2);
        for (int i = 0; i < 3; i++)
        {
            char buf[64];
            format_task_message(buf, sizeof(buf), task_ids[i], ns[i], 0);
            write(to[i][1], buf, strlen(buf) + 1);
            close(to[i][1]);
        }
        int all_correct = 1;
        for (int i = 0; i < 3; i++)
        {
            int result = 0;
            read(from[i][0], &result, sizeof(int));
            close(from[i][0]);
            if (result != expected[i])
                all_correct = 0;
            waitpid(pids[i], NULL, 0);
        }
        TEST_ASSERT(all_correct,
                    "Three concurrent children each process a different task correctly");
    }

    /* Test 67: Parent can assign two tasks sequentially to same child */
    {
        int to[2], from[2];
        pipe(to);
        pipe(from);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(to[1]);
            close(from[0]);
            char buf[64];
            for (int i = 0; i < 2; i++)
            {
                ssize_t n = read(to[0], buf, sizeof(buf));
                if (n <= 0)
                    break;
                int tid, nbits, dummy_type;
                parse_task_message(buf, &tid, &nbits, &dummy_type);
                int result = extract_bits(tid, nbits);
                write(from[1], &result, sizeof(int));
            }
            close(to[0]);
            close(from[1]);
            exit(0);
        }
        else
        {
            close(to[0]);
            close(from[1]);
            char buf[64];
            /* First task: 5_2 -> 1 */
            format_task_message(buf, sizeof(buf), 5, 2, 0);
            write(to[1], buf, strlen(buf) + 1);
            int r1 = 0;
            read(from[0], &r1, sizeof(int));
            /* Second task: 7_3 -> 7 */
            format_task_message(buf, sizeof(buf), 7, 3, 0);
            write(to[1], buf, strlen(buf) + 1);
            int r2 = 0;
            read(from[0], &r2, sizeof(int));
            close(to[1]);
            close(from[0]);
            waitpid(pid, NULL, 0);
            TEST_ASSERT(r1 == extract_bits(5, 2) && r2 == extract_bits(7, 3),
                        "Sequential tasks to same child: both results correct");
        }
    }

    /* Test 68: Child can process many tasks in a loop before pipe closes */
    {
        int to[2], from[2];
        pipe(to);
        pipe(from);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(to[1]);
            close(from[0]);
            char buf[64];
            ssize_t n;
            while ((n = read(to[0], buf, sizeof(buf))) > 0)
            {
                int tid, nbits, dummy_type;
                parse_task_message(buf, &tid, &nbits, &dummy_type);
                int result = extract_bits(tid, nbits);
                write(from[1], &result, sizeof(int));
            }
            close(to[0]);
            close(from[1]);
            exit(0);
        }
        else
        {
            close(to[0]);
            close(from[1]);
            int all_correct = 1;
            for (int i = 0; i < 10; i++)
            {
                char buf[64];
                format_task_message(buf, sizeof(buf), i, 2, 0);
                write(to[1], buf, strlen(buf) + 1);
                int result = 0;
                read(from[0], &result, sizeof(int));
                if (result != extract_bits(i, 2))
                    all_correct = 0;
            }
            close(to[1]); /* signals EOF to child */
            close(from[0]);
            waitpid(pid, NULL, 0);
            TEST_ASSERT(all_correct,
                        "Child processes 10 sequential tasks in a loop, all results correct");
        }
    }
}

/* =========================================================================
 * GROUP 8 — Signal Mechanics
 *
 * Tests signal sending, sigaction registration, and the volatile counter
 * pattern used to safely communicate from handler to main loop.
 * ========================================================================= */

/* A shared counter used as target for signal tests below */
static volatile sig_atomic_t test_signal_counter = 0;

static void test_signal_handler(int sig)
{
    (void)sig; /* suppress unused warning */
    ++test_signal_counter;
}

void test_signal_mechanics(void)
{
    GROUP("Signal Mechanics — sigaction, kill, volatile counter");

    /* Test 69: Counter starts at 0 */
    test_signal_counter = 0;
    TEST_ASSERT(test_signal_counter == 0,
                "volatile sig_atomic_t counter initializes to 0");

    /* Test 70: sigaction registration succeeds (returns 0) */
    struct sigaction sa;
    sa.sa_handler = test_signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    int ret = sigaction(SIGUSR1, &sa, NULL);
    TEST_ASSERT(ret == 0,
                "sigaction() returns 0 on successful handler registration");

    /* Test 71: Sending a signal to self increments the counter */
    test_signal_counter = 0;
    kill(getpid(), SIGUSR1);
    /* Small pause to let handler run */
    struct timespec ts = {0, 10000000}; /* 10 ms */
    nanosleep(&ts, NULL);
    TEST_ASSERT(test_signal_counter == 1,
                "kill(getpid(), SIGUSR1) increments counter to 1");

    /* Test 72: Sending signal twice increments counter to 2 */
    test_signal_counter = 0;
    kill(getpid(), SIGUSR1);
    kill(getpid(), SIGUSR1);
    nanosleep(&ts, NULL);
    TEST_ASSERT(test_signal_counter >= 1,
                "kill() twice: counter incremented at least once (may coalesce)");

    /* Test 73: Decrementing counter back to 0 works correctly */
    test_signal_counter = 1;
    --test_signal_counter;
    TEST_ASSERT(test_signal_counter == 0,
                "Decrementing volatile counter from 1 to 0 works correctly");

    /* Test 74: kill() with valid PID of self returns 0 (success) */
    TEST_ASSERT(signal_sent_successfully(getpid(), SIGUSR1),
                "kill(getpid(), SIGUSR1) returns success (0)");
    nanosleep(&ts, NULL); /* drain the signal */

    /* Test 75: kill() with invalid PID (-999) returns -1 (error) */
    int result = kill(-999, SIGUSR1);
    TEST_ASSERT(result == -1,
                "kill() with invalid PID returns -1");

    /* Test 76: SIGRTMIN is a valid signal number (positive integer) */
    TEST_ASSERT(SIGRTMIN > 0,
                "SIGRTMIN is a positive integer (valid signal number)");

    /* Test 77: SIGRTMIN, SIGRTMIN+1, SIGRTMIN+2 are all distinct */
    TEST_ASSERT(SIGRTMIN != SIGRTMIN + 1 && SIGRTMIN + 1 != SIGRTMIN + 2,
                "SIGRTMIN, SIGRTMIN+1, SIGRTMIN+2 are three distinct signals");

    /* Test 78: Real-time signal can be registered with sigaction */
    struct sigaction sa_rt;
    sa_rt.sa_handler = test_signal_handler;
    sigemptyset(&sa_rt.sa_mask);
    sa_rt.sa_flags = 0;
    TEST_ASSERT(sigaction(SIGRTMIN, &sa_rt, NULL) == 0,
                "sigaction() succeeds for SIGRTMIN");

    /* Test 79: Child sends real-time signal to parent, parent counter increments */
    {
        test_signal_counter = 0;
        struct sigaction sa2;
        sa2.sa_handler = test_signal_handler;
        sigemptyset(&sa2.sa_mask);
        sa2.sa_flags = 0;
        sigaction(SIGRTMIN + 1, &sa2, NULL);

        pid_t parent = getpid();
        pid_t pid = fork();
        if (pid == 0)
        {
            kill(parent, SIGRTMIN + 1);
            exit(0);
        }
        else
        {
            waitpid(pid, NULL, 0);
            nanosleep(&ts, NULL);
            TEST_ASSERT(test_signal_counter >= 1,
                        "Child sends SIGRTMIN+1 to parent, parent counter incremented");
        }
    }

    /* Test 80: sigemptyset clears the mask (returns 0 on success) */
    sigset_t mask;
    TEST_ASSERT(sigemptyset(&mask) == 0,
                "sigemptyset() returns 0 on success");
}

/* =========================================================================
 * GROUP 9 — Argument Validation
 *
 * Tests the validate_args logic. We test the underlying checks directly
 * rather than calling validate_args (which calls exit on failure), so
 * we replicate the validation logic here.
 * ========================================================================= */

/* Mirrors the validation logic from validate_args without calling exit() */
static int args_are_valid(int argc, char *argv[])
{
    if (argc != 4)
        return 0;
    int num_tasks = atoi(argv[1]);
    int max_bits = atoi(argv[2]);
    int num_cores = atoi(argv[3]);
    if (num_tasks <= 0)
        return 0;
    if (max_bits <= 0)
        return 0;
    if (num_cores <= 0)
        return 0;
    return 1;
}

void test_argument_validation(void)
{
    GROUP("Argument Validation — num_tasks and max_bits");

    /* Test 81: Valid args "10 5 3" -> passes */
    char *valid1[] = {"scheduler", "10", "5", "3"};
    TEST_ASSERT(args_are_valid(4, valid1) == 1,
                "Valid args: num_tasks=10, max_bits=5, num_cores=3 -> passes");

    /* Test 82: num_tasks=1, max_bits=1, num_cores=1 (minimum valid) */
    char *valid2[] = {"scheduler", "1", "1", "1"};
    TEST_ASSERT(args_are_valid(4, valid2) == 1,
                "Minimum valid args: num_tasks=1, max_bits=1, num_cores=1 -> passes");

    /* Test 83: Large valid values -> passes */
    char *valid3[] = {"scheduler", "9999", "32", "8"};
    TEST_ASSERT(args_are_valid(4, valid3) == 1,
                "Large valid args: num_tasks=9999, max_bits=32, num_cores=8 -> passes");

    /* Test 84: num_tasks=0 is invalid */
    char *inv1[] = {"scheduler", "0", "5", "3"};
    TEST_ASSERT(args_are_valid(4, inv1) == 0,
                "num_tasks=0 is invalid -> fails");

    /* Test 85: max_bits=0 is invalid */
    char *inv2[] = {"scheduler", "10", "0", "3"};
    TEST_ASSERT(args_are_valid(4, inv2) == 0,
                "max_bits=0 is invalid -> fails");

    /* Test 86: Negative num_tasks is invalid */
    char *inv3[] = {"scheduler", "-5", "3", "3"};
    TEST_ASSERT(args_are_valid(4, inv3) == 0,
                "Negative num_tasks=-5 is invalid -> fails");

    /* Test 87: Negative max_bits is invalid */
    char *inv4[] = {"scheduler", "10", "-3", "3"};
    TEST_ASSERT(args_are_valid(4, inv4) == 0,
                "Negative max_bits=-3 is invalid -> fails");

    /* Test 88: Too few args (only one integer given) */
    char *inv5[] = {"scheduler", "10"};
    TEST_ASSERT(args_are_valid(2, inv5) == 0,
                "Too few args (argc=2) -> fails");

    /* Test 89: Too many args (five arguments given) */
    char *inv6[] = {"scheduler", "10", "5", "3", "extra"};
    TEST_ASSERT(args_are_valid(5, inv6) == 0,
                "Too many args (argc=5) -> fails");

    /* Test 90: No args at all */
    char *inv7[] = {"scheduler"};
    TEST_ASSERT(args_are_valid(1, inv7) == 0,
                "No args (argc=1) -> fails");
}

/* =========================================================================
 * GROUP 10 — Integration: End-to-End Task Cycles
 *
 * Simulates the full scheduler flow — format, send, process, return result —
 * across multiple tasks and cores, verifying correctness end-to-end.
 * ========================================================================= */
void test_integration(void)
{
    GROUP("Integration — End-to-End Task Cycles");

    int dummy_type = 0;

    /* Test 91: extract_bits result is consistent with manual bitmask */
    for (int tid = 0; tid < 16; tid++)
    {
        for (int n = 1; n <= 4; n++)
        {
            int expected = tid & ((1 << n) - 1);
            if (extract_bits(tid, n) != expected)
            {
                TEST_ASSERT(0, "extract_bits consistent with manual bitmask (FAILED)");
                return;
            }
        }
    }
    TEST_ASSERT(1,
                "extract_bits consistent with manual bitmask for task_id 0..15, n 1..4");

    /* Test 92: Message round-trip preserves task_id and n for 20 random pairs */
    {
        srand(42);
        int all_ok = 1;
        for (int i = 0; i < 20; i++)
        {
            int tid = rand() % 1000;
            int n = rand() % 31 + 1;
            char buf[64];
            format_task_message(buf, sizeof(buf), tid, n, 0);
            int out_tid, out_n, dummy_type;
            parse_task_message(buf, &out_tid, &out_n, &dummy_type);
            if (out_tid != tid || out_n != n)
            {
                all_ok = 0;
                break;
            }
        }
        TEST_ASSERT(all_ok,
                    "20 random task messages round-trip through format/parse correctly");
    }

    /* Test 93: Full single-task cycle through two pipes with a forked child */
    {
        int to[2], from[2];
        pipe(to);
        pipe(from);
        pid_t pid = fork();
        if (pid == 0)
        {
            close(to[1]);
            close(from[0]);
            char buf[64] = {0};
            read(to[0], buf, sizeof(buf));
            int tid, n;
            parse_task_message(buf, &tid, &n, &dummy_type);
            int result = extract_bits(tid, n);
            write(from[1], &result, sizeof(int));
            close(to[0]);
            close(from[1]);
            exit(0);
        }
        else
        {
            close(to[0]);
            close(from[1]);
            char buf[64];
            format_task_message(buf, sizeof(buf), 6, 2, 0); /* expect 6 & 3 = 2 */
            write(to[1], buf, strlen(buf) + 1);
            int result = 0;
            read(from[0], &result, sizeof(int));
            close(to[1]);
            close(from[0]);
            waitpid(pid, NULL, 0);
            TEST_ASSERT(result == extract_bits(6, 2),
                        "Full single-task cycle: task_id=6, n=2, result matches extract_bits");
        }
    }

    /* Test 94: Verify extract_bits(task_id=0, n) is always 0 for n=1..8 */
    {
        int all_zero = 1;
        for (int n = 1; n <= 8; n++)
        {
            if (extract_bits(0, n) != 0)
            {
                all_zero = 0;
                break;
            }
        }
        TEST_ASSERT(all_zero,
                    "extract_bits(0, n) == 0 for all n from 1 to 8");
    }

    /* Test 95: extract_bits gives different results for different n on same task_id */
    {
        int r1 = extract_bits(12, 1); /* 12 = 1100, n=1 -> 0 */
        int r2 = extract_bits(12, 2); /* n=2 -> 00 = 0 */
        int r3 = extract_bits(12, 3); /* n=3 -> 100 = 4 */
        int r4 = extract_bits(12, 4); /* n=4 -> 1100 = 12 */
        TEST_ASSERT(r1 == 0 && r2 == 0 && r3 == 4 && r4 == 12,
                    "extract_bits(12, 1..4) gives correct sequence: 0, 0, 4, 12");
    }

    /* Test 96: Parent correctly reaps all three child processes */
    {
        pid_t pids[3];
        for (int i = 0; i < 3; i++)
        {
            pids[i] = fork();
            if (pids[i] == 0)
                exit(i);
        }
        int all_reaped = 1;
        for (int i = 0; i < 3; i++)
        {
            int status;
            pid_t ret = waitpid(pids[i], &status, 0);
            if (ret != pids[i] || !WIFEXITED(status))
                all_reaped = 0;
        }
        TEST_ASSERT(all_reaped,
                    "Parent successfully reaps all 3 child processes with waitpid");
    }

    /* Test 97: Closing all write ends makes all children exit their read loops */
    {
        int fds[3][2];
        pid_t pids[3];
        for (int i = 0; i < 3; i++)
            pipe(fds[i]);
        for (int i = 0; i < 3; i++)
        {
            pids[i] = fork();
            if (pids[i] == 0)
            {
                for (int j = 0; j < 3; j++)
                    close(fds[j][1]);
                char buf[8];
                while (read(fds[i][0], buf, sizeof(buf)) > 0)
                    ;
                close(fds[i][0]);
                exit(7); /* unique exit code to confirm clean exit */
            }
        }
        for (int i = 0; i < 3; i++)
        {
            close(fds[i][0]);
            close(fds[i][1]); /* closing write end signals EOF to child */
        }
        int all_exited_cleanly = 1;
        for (int i = 0; i < 3; i++)
        {
            int status;
            waitpid(pids[i], &status, 0);
            if (!WIFEXITED(status) || WEXITSTATUS(status) != 7)
                all_exited_cleanly = 0;
        }
        TEST_ASSERT(all_exited_cleanly,
                    "Closing write ends causes all 3 children to exit their read loops cleanly");
    }

    /* Test 98: n=max_bits gives result within valid range [0, 2^max_bits - 1] */
    {
        int max_bits = 5;
        int max_val = (1 << max_bits) - 1;
        int in_range = 1;
        for (int tid = 0; tid < 50; tid++)
        {
            int result = extract_bits(tid, max_bits);
            if (result < 0 || result > max_val)
            {
                in_range = 0;
                break;
            }
        }
        TEST_ASSERT(in_range,
                    "extract_bits(tid, max_bits=5) always in range [0, 31] for tid 0..49");
    }

    /* Test 99: n from rand() % max_bits + 1 is always in [1, max_bits] */
    {
        srand(123);
        int max_bits = 8;
        int valid = 1;
        for (int i = 0; i < 100; i++)
        {
            int n = rand() % max_bits + 1;
            if (n < 1 || n > max_bits)
            {
                valid = 0;
                break;
            }
        }
        TEST_ASSERT(valid,
                    "rand() %% max_bits + 1 always produces n in [1, max_bits]");
    }

    /* Test 100: idle-core state is correctly toggled by marking busy then idle */
    {
        NUM_CORES = 3;
        isCoreIdle = malloc(3 * sizeof(int));
        core_is_idle[0] = 1;
        core_is_idle[1] = 1;
        core_is_idle[2] = 1;
        /* Simulate assigning a task to core 0 */
        core_is_idle[0] = 0;
        int first = find_idle_core();
        /* Simulate core 0 finishing and becoming idle */
        core_is_idle[0] = 1;
        int second = find_idle_core();
        free(isCoreIdle);
        isCoreIdle = NULL;
        TEST_ASSERT(first == 1 && second == 0,
                    "Toggling core 0 busy then idle: find_idle_core gives 1 then 0");
    }
}

/* =========================================================================
 * GROUP 12 — Task Types: popcount, parity, reverseBits, extractBits
 *
 * Tests each compute function in isolation.
 * ========================================================================= */
void test_task_types(void)
{
    GROUP("Task Types — popcount");

    /* Test 113: popcount(0) == 0 */
    TEST_ASSERT(popcount_bits(0) == 0,
                "popcount(0) == 0");

    /* Test 114: popcount(1) == 1 */
    TEST_ASSERT(popcount_bits(1) == 1,
                "popcount(1) == 1");

    /* Test 115: popcount(7) == 3  (binary 111) */
    TEST_ASSERT(popcount_bits(7) == 3,
                "popcount(7) == 3  [binary 111]");

    /* Test 116: popcount(255) == 8 */
    TEST_ASSERT(popcount_bits(255) == 8,
                "popcount(255) == 8  [all 8 bits set]");

    GROUP("Task Types — parity");

    /* Test 117: parity(0) == 0 (even number of set bits) */
    TEST_ASSERT(parity_bits(0) == 0,
                "parity(0) == 0  [0 bits set, even]");

    /* Test 118: parity(1) == 1 (odd) */
    TEST_ASSERT(parity_bits(1) == 1,
                "parity(1) == 1  [1 bit set, odd]");

    /* Test 119: parity(3) == 0  (binary 11 — two bits set) */
    TEST_ASSERT(parity_bits(3) == 0,
                "parity(3) == 0  [binary 11, two bits set, even]");

    /* Test 120: parity(7) == 1  (binary 111 — three bits set) */
    TEST_ASSERT(parity_bits(7) == 1,
                "parity(7) == 1  [binary 111, three bits set, odd]");

    GROUP("Task Types — reverseBits");

    /* Test 121: reverseBits(1, 4) == 8  (0001 reversed in 4 bits = 1000) */
    TEST_ASSERT(reverse_bits(1, 4) == 8,
                "reverseBits(1, 4) == 8  [0001 reversed in 4 bits = 1000]");

    /* Test 122: reverseBits(6, 4) == 6  (0110 reversed in 4 bits = 0110) */
    TEST_ASSERT(reverse_bits(6, 4) == 6,
                "reverseBits(6, 4) == 6  [0110 reversed in 4 bits = 0110]");
}

/* =========================================================================
 * main — Run all test groups and print summary
 * ========================================================================= */

/* =========================================================================
 * GROUP 11 — Task Queue: FIFO, Priority, and Round-Robin
 *
 * Tests initQueue, enqueue, dequeue under each scheduling policy.
 * Pure logic tests — no forking or pipes needed.
 * ========================================================================= */
void test_task_queue(void)
{
    GROUP("Task Queue — FIFO ordering");

    TaskQueue q;
    Task out;

    /* Test 101: initQueue creates an empty queue */
    init_queue(&q, 10);
    TEST_ASSERT(q.count == 0,
                "initQueue: count is 0 after init");

    /* Test 102: dequeue on empty queue returns 0 */
    g_policy = POLICY_FIFO;
    TEST_ASSERT(dequeue_task(&q, &out) == 0,
                "dequeue on empty queue returns 0");

    /* Test 103: enqueue increases count */
    Task t1 = {.taskID = 0, .n = 1, .priority = 5};
    enqueue_task(&q, t1);
    TEST_ASSERT(q.count == 1,
                "enqueue: count becomes 1 after one enqueue");

    /* Test 104: FIFO — first enqueued is first dequeued */
    Task t2 = {.taskID = 1, .n = 2, .priority = 3};
    Task t3 = {.taskID = 2, .n = 3, .priority = 7};
    enqueue_task(&q, t2);
    enqueue_task(&q, t3);
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 0,
                "FIFO: first dequeued task is the first enqueued (taskID=0)");

    /* Test 105: FIFO — second dequeue gives second enqueued task */
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 1,
                "FIFO: second dequeue gives taskID=1");

    /* Test 106: FIFO — count decrements correctly */
    TEST_ASSERT(q.count == 1,
                "FIFO: count is 1 after two dequeues from three");

    /* Test 107: FIFO — last dequeue gives taskID=2 and count reaches 0 */
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 2 && q.count == 0,
                "FIFO: last dequeue gives taskID=2, count back to 0");

    free_queue(&q);

    GROUP("Task Queue — Priority ordering");

    /* Test 108: PRIORITY — lowest priority value dequeued first */
    init_queue(&q, 10);
    g_policy = POLICY_PRIORITY;
    Task pa = {.taskID = 10, .n = 1, .priority = 8};
    Task pb = {.taskID = 11, .n = 1, .priority = 2}; /* highest priority */
    Task pc = {.taskID = 12, .n = 1, .priority = 5};
    enqueue_task(&q, pa);
    enqueue_task(&q, pb);
    enqueue_task(&q, pc);
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 11,
                "PRIORITY: task with lowest priority value (2) dequeued first");

    /* Test 109: PRIORITY — second dequeue gives next lowest priority */
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 12,
                "PRIORITY: second dequeue gives priority=5 task (taskID=12)");

    /* Test 110: PRIORITY — last dequeue gives highest priority value */
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 10,
                "PRIORITY: last dequeue gives priority=8 task (taskID=10)");

    free_queue(&q);

    GROUP("Task Queue — Round-Robin ordering");

    /* Test 111: ROUND_ROBIN with FIFO policy dequeues from head same as FIFO */
    init_queue(&q, 10);
    g_policy = POLICY_ROUND_ROBIN;
    g_rr_next = 0;
    Task ra = {.taskID = 20, .n = 1, .priority = 0};
    Task rb = {.taskID = 21, .n = 1, .priority = 0};
    Task rc = {.taskID = 22, .n = 1, .priority = 0};
    enqueue_task(&q, ra);
    enqueue_task(&q, rb);
    enqueue_task(&q, rc);
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 20,
                "ROUND_ROBIN queue: dequeue still takes from head (taskID=20 first)");

    /* Test 112: ROUND_ROBIN queue: second dequeue gives taskID=21 */
    dequeue_task(&q, &out);
    TEST_ASSERT(out.taskID == 21,
                "ROUND_ROBIN queue: second dequeue gives taskID=21");

    free_queue(&q);
}

int main(void)
{
    printf("=======================================================\n");
    printf("  scheduler.c Unit Tests\n");
    printf("=======================================================\n");

    test_extract_bits_basic();      /* Tests   1-10  */
    test_extract_bits_edge();       /* Tests  11-20  */
    test_format_task_message();     /* Tests  21-30  */
    test_parse_task_message();      /* Tests  31-40  */
    test_find_idle_core();          /* Tests  41-50  */
    test_pipe_mechanics();          /* Tests  51-60  */
    test_fork_pipe_communication(); /* Tests  61-68  */
    test_signal_mechanics();        /* Tests  69-80  */
    test_argument_validation();     /* Tests  81-90  */
    test_integration();             /* Tests  91-100 */
    test_task_queue();              /* Tests 101-112 */
    test_task_types();              /* Tests 113-122 */

    printf("\n=======================================================\n");
    printf("  Results: %d / %d passed", tests_passed, tests_run);
    if (tests_failed == 0)
    {
        printf("  ✓ ALL TESTS PASSED\n");
    }
    else
    {
        printf("  ✗ %d FAILED\n", tests_failed);
    }
    printf("=======================================================\n");

    return tests_failed > 0 ? 1 : 0;
}
