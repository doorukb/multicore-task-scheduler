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
void parseTaskMessage(char *message, int *taskIdOut, int *n);
void formatTaskMessage(char *buffer, int size, int taskID, int n);
int findIdleCore(void);
void assignTaskToCore(int coreIndex, Task t);
void collectResult(int coreIndex);
void closeWriteEnds(void);
void reap(void);
void showResults(void);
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
#endif

#endif
