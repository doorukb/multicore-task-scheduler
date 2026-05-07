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

#define NUM_CORES 3

extern volatile sig_atomic_t msg_num_core0;
extern volatile sig_atomic_t msg_num_core1;
extern volatile sig_atomic_t msg_num_core2;

extern int mainToCore[NUM_CORES][2];
extern int coreToMain[NUM_CORES][2];
extern pid_t main_pid;
extern pid_t childProcessID[NUM_CORES];
extern int isCoreIdle[NUM_CORES];
extern int currentTask[NUM_CORES];
extern int *resultsPerCore[NUM_CORES];
extern int resultCountPerCore[NUM_CORES];

void no_interrupt_sleep(int sec);
void createPipesForCore(int coreIndex);
void closeUnusedPipeEnds_child(int coreIndex);
void closeUnusedPipeEnds_parent(int coreIndex);
void registerSignalHandler(int coreIndex);
void signalHandlerCore_0(int sig);
void signalHandlerCore_1(int sig);
void signalHandlerCore_2(int sig);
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
void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits);

#endif
