#ifndef SCHEDULER_H
#define SCHEDULER_H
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

#define NUM_TASK_TYPES 6
#define SCALE_UP_THRESHOLD 2
#define STREAM_HIGH_WATER 12
#define STREAM_INITIAL_BURST 8
#define SCALE_DOWN_EMPTY_TICKS 50

extern int NUM_CORES;

extern volatile sig_atomic_t *msg_num_cores;
extern volatile sig_atomic_t g_shutdown_requested;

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
    TASK_BIT_REVERSE = 3,
    TASK_ROTATE_LEFT = 4,
    TASK_CLZ = 5
} TaskType;

typedef enum
{
    POLICY_FIFO,
    POLICY_PRIORITY,
    POLICY_ROUND_ROBIN
} SchedulingPolicy;

extern SchedulingPolicy g_policy;
extern int g_rr_next;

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

typedef struct
{
    int active;
    pid_t pid;
    int isIdle;
    int currentTask;
    int resultCount;
    int *results;
} CoreSlot;

extern int g_min_cores;
extern int g_max_cores;
extern CoreSlot *g_cores;
extern int g_core_capacity;

extern int g_next_task_id;
extern int g_tasks_submitted;
extern int g_scale_up_count;
extern int g_scale_down_count;

typedef struct
{
    int taskID;
    int coreIndex;
    TaskType type;
    int n;
    int result;
    struct timespec enqueuedAt;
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
void signalHandlerShutdown(int sig);
void registerSignalHandler(int coreIndex);
void registerShutdownHandler(void);
void runCore(int coreIndex);
int extractBits(int taskID, int n);
int popcount(int x);
int parity(int x);
int reverseBits(int x, int bits);
int rotateLeft(int taskID, int n);
int countLeadingZeros(int x);
void parseTaskMessage(char *message, int *taskIdOut, int *n, int *typeOut);
void formatTaskMessage(char *buffer, int size, int taskID, int n, int type);
int findIdleCore(void);
int countActiveCores(void);
int shouldScaleUp(int queue_depth);
int shouldScaleDown(int queue_depth, int empty_ticks);
int findRetireCandidate(void);
void spawnCore(int index);
void retireCore(int index);
void maybeAutoScale(void);
void streamEnqueueNext(int total_tasks, int max_bits);
Task makeRandomTask(int task_id, int max_bits);
void assignTaskToCore(int coreIndex, Task t);
void collectResult(int coreIndex);
void closeWriteEnds(void);
void reap(void);
void showResults(void);
void showStatistics(int total_tasks);
void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits,
                       int *minCores, int *maxCores, SchedulingPolicy *policy);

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
#define rotate_left rotateLeft
#define clz_bits countLeadingZeros
#define should_scale_up shouldScaleUp
#define should_scale_down shouldScaleDown
#define stream_enqueue_next streamEnqueueNext
#define spawn_core spawnCore
#define retire_core retireCore
#define make_random_task makeRandomTask
double test_percentile(double *values, int count, double pct);
double test_queue_wait_seconds(const TaskRecord *rec);
#endif

#endif