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
 * Statistics: per-task timing records and program-start reference
 * ------------------------------------------------------------------------- */
typedef struct
{
    int taskID;
    int coreIndex;
    double assign_ms;  /* ms after prog_start when task was assigned */
    double collect_ms; /* ms after prog_start when result was collected */
} TaskRecord;

extern struct timespec prog_start;
extern TaskRecord *taskLog;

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
void assignTaskToCore(int coreIndex, int taskID, int maxBits);
void collectResult(int coreIndex);
void closeWriteEnds(void);
void reap(void);
void showResults(void);
void showStatistics(int total_tasks);
void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits, int *numCores);

/* Aliases so the test file's snake_case calls resolve to the implementation */
#ifdef TESTING
#define extract_bits extractBits
#define format_task_message formatTaskMessage
#define parse_task_message parseTaskMessage
#define find_idle_core findIdleCore
#define core_is_idle isCoreIdle
#endif

#endif
