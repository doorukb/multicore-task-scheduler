#ifndef SCHEDULER_H
#define SCHEDULER_H

/* siginfo_t, SA_SIGINFO, sigaction(), kill(), nanosleep(), CLOCK_MONOTONIC,
 * etc. are POSIX (not ISO C), so under a strict standard like -std=c11
 * (no GNU extensions) glibc won't declare any of them without an explicit
 * feature-test macro requesting POSIX -- the whole project failed to
 * compile under -std=c11 without this. */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <string.h>
#include <time.h>
#include <errno.h>

extern int NUM_CORES;

extern volatile sig_atomic_t *msg_num_cores;

extern int (*mainToCore)[2];
extern int (*coreToMain)[2];
extern pid_t main_pid;
extern pid_t *childProcessID;
extern int *isCoreIdle;
extern int *currentTask;
extern int **resultsPerCore;
extern int *resultCountPerCore;

typedef enum
{
    TASK_EXTRACT_BITS = 0,
    TASK_POPCOUNT = 1,
    TASK_PARITY = 2,
    TASK_BIT_REVERSE = 3
} TaskType;

typedef enum
{
    POLICY_FIFO,
    POLICY_PRIORITY,
    POLICY_ROUND_ROBIN
} SchedulingPolicy;

extern SchedulingPolicy g_policy;
extern int g_rr_next; /* round-robin cursor */

typedef struct
{
    int taskID;
    int n;
    int priority;
    TaskType type;
} Task;

typedef struct
{
    Task *tasks;
    int head;
    int tail;
    int count;
    int capacity;
} TaskQueue;

extern TaskQueue g_queue;

/* One entry per task, indexed by taskID, recording when it was handed to a
 * core and when its result came back -- the basis for the per-task and
 * per-core statistics showStatistics() prints after the run completes. */
typedef struct
{
    int taskID;
    int coreIndex;
    TaskType type;
    int n;
    int result;
    struct timespec assignedAt;
    struct timespec completedAt;
} TaskRecord;

extern TaskRecord *taskLog;

void initQueue(TaskQueue *q, int capacity);
void enqueue(TaskQueue *q, Task t);
int dequeue(TaskQueue *q, Task *out);
void freeQueue(TaskQueue *q);

void no_interrupt_sleep(int sec);
void createPipesForCore(int coreIndex);
void closeUnusedPipeEnds_child(int coreIndex);
void closeUnusedPipeEnds_parent(int coreIndex);
void signalHandlerCore(int sig, siginfo_t *info, void *ucontext);
void registerSignalHandler(int coreIndex);
void runCore(int coreIndex);
int extractBits(int taskID, int n);
int popcount(int x);
int parity(int x);
int reverseBits(int x, int bits);
void parseTaskMessage(char *message, int *taskIdOut, int *n, int *typeOut);
void formatTaskMessage(char *buffer, int size, int taskID, int n, int type);
int findIdleCore(void);
void assignTaskToCore(int coreIndex, Task t);
void collectResult(int coreIndex);
void closeWriteEnds(void);
void reap(void);
void showResults(void);
void showStatistics(int total_tasks);
void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits,
                       int *numCores, SchedulingPolicy *policy);

#ifdef TESTING
#define extract_bits extractBits
#define format_task_message formatTaskMessage
#define parse_task_message parseTaskMessage
#define find_idle_core findIdleCore
#define core_is_idle isCoreIdle
#define init_queue initQueue
#define enqueue_task enqueue
#define dequeue_task dequeue
#define free_queue freeQueue
#define popcount_bits popcount
#define parity_bits parity
#define reverse_bits reverseBits
#endif

#endif
