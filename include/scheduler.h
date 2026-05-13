#ifndef SCHEDULER_H
#define SCHEDULER_H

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

/* -------------------------------------------------------------------------
 * Task type
 * ---------------------------------------------------------------------- */
typedef enum
{
    TASK_EXTRACT_BITS = 0,
    TASK_POPCOUNT = 1,
    TASK_PARITY = 2,
    TASK_BIT_REVERSE = 3
} TaskType;

/* -------------------------------------------------------------------------
 * Scheduling policy
 * ---------------------------------------------------------------------- */
typedef enum
{
    POLICY_FIFO,
    POLICY_PRIORITY,
    POLICY_ROUND_ROBIN
} SchedulingPolicy;

extern SchedulingPolicy g_policy;
extern int g_rr_next; /* round-robin cursor */

/* -------------------------------------------------------------------------
 * Task
 * ---------------------------------------------------------------------- */
typedef struct
{
    int taskID;
    int n;         /* number of bits to extract (pre-assigned) */
    int priority;  /* lower value = higher priority; used by POLICY_PRIORITY */
    TaskType type; /* compute operation to perform */
} Task;

/* -------------------------------------------------------------------------
 * Task queue
 * ---------------------------------------------------------------------- */
typedef struct
{
    Task *tasks;
    int head;
    int tail;
    int count;
    int capacity;
} TaskQueue;

extern TaskQueue g_queue;

void initQueue(TaskQueue *q, int capacity);
void enqueue(TaskQueue *q, Task t);
int dequeue(TaskQueue *q, Task *out); /* returns 1 on success, 0 if empty */
void freeQueue(TaskQueue *q);

/* -------------------------------------------------------------------------
 * Core / scheduler functions
 * ---------------------------------------------------------------------- */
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
void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits,
                       int *numCores, SchedulingPolicy *policy);

/* Aliases so the test file's snake_case calls resolve to the implementation */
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
