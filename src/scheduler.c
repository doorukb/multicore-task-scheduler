#include "scheduler.h"
#include <stdlib.h>
#include <time.h>

int NUM_CORES = 0;
volatile sig_atomic_t *msg_num_cores = NULL;

int (*mainToCore)[2] = NULL;
int (*coreToMain)[2] = NULL;
pid_t main_pid;
pid_t *childProcessID = NULL;
int *isCoreIdle = NULL;
int *currentTask = NULL;
int **resultsPerCore = NULL;
int *resultCountPerCore = NULL;

/* Statistics */
struct timespec prog_start;
TaskRecord *taskLog = NULL;

static double ms_since(struct timespec t0)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (now.tv_sec - t0.tv_sec) * 1000.0 +
		   (now.tv_nsec - t0.tv_nsec) / 1.0e6;
}

void no_interrupt_sleep(int sec)
{
	struct timespec req, rem;
	req.tv_sec = sec;
	req.tv_nsec = 0;
	while (nanosleep(&req, &rem) == -1)
	{
		if (errno == EINTR)
			req = rem;
	}
}

void createPipesForCore(int coreIndex)
{
	if (pipe(mainToCore[coreIndex]) == -1)
	{
		perror("Error : creating pipe from main to core failed.\n");
		exit(1);
	}
	if (pipe(coreToMain[coreIndex]) == -1)
	{
		perror("Error : creating pipe from core to main failed.\n");
		exit(1);
	}
}

void closeUnusedPipeEnds_child(int coreIndex)
{
	close(mainToCore[coreIndex][1]);
	close(coreToMain[coreIndex][0]);
	for (int i = 0; i < NUM_CORES; i++)
	{
		if (i != coreIndex)
		{
			close(mainToCore[i][0]);
			close(mainToCore[i][1]);
			close(coreToMain[i][0]);
			close(coreToMain[i][1]);
		}
	}
}

void closeUnusedPipeEnds_parent(int coreIndex)
{
	close(mainToCore[coreIndex][0]);
	close(coreToMain[coreIndex][1]);
}

void signalHandlerCore(int sig, siginfo_t *info, void *ucontext)
{
	(void)info;
	(void)ucontext;
	int coreIndex = sig - SIGRTMIN;
	msg_num_cores[coreIndex]++;
}

void registerSignalHandler(int coreIndex)
{
	struct sigaction sa;
	sa.sa_sigaction = signalHandlerCore;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_SIGINFO;
	if (sigaction(SIGRTMIN + coreIndex, &sa, NULL) == -1)
	{
		perror("error : sigaction failed.\n");
		exit(1);
	}
}

int extractBits(int taskID, int n)
{
	return taskID & ((1 << n) - 1);
}

void formatTaskMessage(char *buffer, int size, int taskID, int n)
{
	snprintf(buffer, size, "%d_%d", taskID, n);
}

void parseTaskMessage(char *message, int *taskIdOut, int *n)
{
	sscanf(message, "%d_%d", taskIdOut, n);
}

void runCore(int coreIndex)
{
	char buffer[64];
	ssize_t bytes;
	while ((bytes = read(mainToCore[coreIndex][0], buffer, sizeof(buffer))) > 0)
	{
		int taskID;
		int n;
		parseTaskMessage(buffer, &taskID, &n);
		printf("Core %d received task %d, we are extracting %d bits\n", coreIndex, taskID, n);
		fflush(stdout);
		no_interrupt_sleep(rand() % 3 + 1);
		int result = extractBits(taskID, n);
		printf("Core %d finished task %d, result = %d \n", coreIndex, taskID, result);
		fflush(stdout);
		write(coreToMain[coreIndex][1], &result, sizeof(int));
		kill(main_pid, SIGRTMIN + coreIndex);
	}
	printf("Core %d 's pipe is now closed\n", coreIndex);
	fflush(stdout);
	close(mainToCore[coreIndex][0]);
	close(coreToMain[coreIndex][1]);
	exit(0);
}

int findIdleCore(void)
{
	for (int i = 0; i < NUM_CORES; i++)
	{
		if (isCoreIdle[i])
			return i;
	}
	return -1;
}

void assignTaskToCore(int coreIndex, int taskID, int maxBits)
{
	int n = rand() % maxBits + 1;
	char buffer[64];
	formatTaskMessage(buffer, sizeof(buffer), taskID, n);
	printf("Assigning task %d to core %d \n", taskID, coreIndex);
	fflush(stdout);
	write(mainToCore[coreIndex][1], buffer, strlen(buffer) + 1);
	isCoreIdle[coreIndex] = 0;
	currentTask[coreIndex] = taskID;
	if (taskLog)
	{
		taskLog[taskID].taskID = taskID;
		taskLog[taskID].coreIndex = coreIndex;
		taskLog[taskID].assign_ms = ms_since(prog_start);
		taskLog[taskID].collect_ms = -1.0;
	}
}

void collectResult(int coreIndex)
{
	int result;
	read(coreToMain[coreIndex][0], &result, sizeof(int));
	int taskID = currentTask[coreIndex];
	int index = resultCountPerCore[coreIndex];
	resultsPerCore[coreIndex][index] = result;
	resultCountPerCore[coreIndex]++;

	printf("Collected result %d for task %d from core %d \n", result, taskID, coreIndex);
	fflush(stdout);

	if (taskLog)
		taskLog[taskID].collect_ms = ms_since(prog_start);

	--msg_num_cores[coreIndex];
	isCoreIdle[coreIndex] = 1;
}

void closeWriteEnds(void)
{
	printf("\n");
	for (int i = 0; i < NUM_CORES; i++)
	{
		printf("Closing write end of core %d \n", i);
		fflush(stdout);
		close(mainToCore[i][1]);
	}
	printf("\n");
}

void reap(void)
{
	for (int i = 0; i < NUM_CORES; i++)
	{
		waitpid(childProcessID[i], NULL, 0);
	}
}

void showResults(void)
{
	printf("\n");
	for (int i = 0; i < NUM_CORES; i++)
	{
		printf("Core %d : ", i + 1);
		for (int j = 0; j < resultCountPerCore[i]; j++)
		{
			if (j == 0)
				printf(" %d", resultsPerCore[i][j]);
			else
				printf(", %d", resultsPerCore[i][j]);
		}
		printf("\n");
	}
}

void showStatistics(int total_tasks)
{
	double wall_ms = ms_since(prog_start);
	printf("\n=== Execution Statistics ===\n");
	printf("Total wall-clock time : %.2f ms\n", wall_ms);
	printf("Throughput            : %.2f tasks/sec\n",
		   total_tasks / (wall_ms / 1000.0));

	double total_turnaround = 0.0;
	for (int i = 0; i < total_tasks; i++)
	{
		double ta = taskLog[i].collect_ms - taskLog[i].assign_ms;
		total_turnaround += ta;
		printf("  Task %3d -> core %d : turnaround = %.2f ms\n",
			   taskLog[i].taskID, taskLog[i].coreIndex, ta);
	}
	printf("Avg turnaround        : %.2f ms\n",
		   total_turnaround / total_tasks);

	for (int c = 0; c < NUM_CORES; c++)
	{
		double busy = 0.0;
		for (int i = 0; i < total_tasks; i++)
		{
			if (taskLog[i].coreIndex == c)
				busy += taskLog[i].collect_ms - taskLog[i].assign_ms;
		}
		printf("  Core %d utilization : %.1f%%\n", c, busy / wall_ms * 100.0);
	}
}

void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits, int *numCores)
{
	if (argc != 4)
	{
		fprintf(stderr, "Usage: %s <num_tasks> <max_bits> <num_cores>\n", argv[0]);
		exit(1);
	}
	*tasksDone = atoi(argv[1]);
	*maxBits = atoi(argv[2]);
	*numCores = atoi(argv[3]);
	if (*tasksDone <= 0 || *maxBits <= 0 || *numCores <= 0)
	{
		fprintf(stderr, "Error: all arguments must be positive integers\n");
		exit(1);
	}
	int maxRtSigs = SIGRTMAX - SIGRTMIN + 1;
	if (*numCores > maxRtSigs)
	{
		fprintf(stderr, "Error: num_cores cannot exceed %d (available RT signals)\n", maxRtSigs);
		exit(1);
	}
}

#ifndef TESTING
int main(int argc, char *argv[])
{
	int total_tasks;
	int max_bits;
	int num_cores;
	validateArguments(argc, argv, &total_tasks, &max_bits, &num_cores);
	NUM_CORES = num_cores;
	srand((unsigned int)time(NULL));
	main_pid = getpid();

	msg_num_cores = calloc(NUM_CORES, sizeof(sig_atomic_t));
	mainToCore = malloc(NUM_CORES * sizeof(*mainToCore));
	coreToMain = malloc(NUM_CORES * sizeof(*coreToMain));
	childProcessID = malloc(NUM_CORES * sizeof(pid_t));
	isCoreIdle = malloc(NUM_CORES * sizeof(int));
	currentTask = malloc(NUM_CORES * sizeof(int));
	resultsPerCore = malloc(NUM_CORES * sizeof(int *));
	resultCountPerCore = malloc(NUM_CORES * sizeof(int));

	if (!msg_num_cores || !mainToCore || !coreToMain || !childProcessID ||
		!isCoreIdle || !currentTask || !resultsPerCore || !resultCountPerCore)
	{
		fprintf(stderr, "malloc failed\n");
		exit(1);
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		isCoreIdle[i] = 1;
		resultCountPerCore[i] = 0;
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		resultsPerCore[i] = malloc((size_t)total_tasks * sizeof(int));
		if (!resultsPerCore[i])
		{
			fprintf(stderr, "malloc failed\n");
			exit(1);
		}
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		createPipesForCore(i);
	}

	taskLog = malloc((size_t)total_tasks * sizeof(TaskRecord));
	if (!taskLog)
	{
		fprintf(stderr, "malloc failed\n");
		exit(1);
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		pid_t pid = fork();
		if (pid == -1)
		{
			fprintf(stderr, "fork failed\n");
			exit(1);
		}
		else if (pid == 0)
		{
			closeUnusedPipeEnds_child(i);
			runCore(i);
		}
		childProcessID[i] = pid;
		closeUnusedPipeEnds_parent(i);
		printf("Core %d created with process id %d \n", i, pid);
		fflush(stdout);
	}
	printf("\n");

	for (int i = 0; i < NUM_CORES; i++)
	{
		registerSignalHandler(i);
	}

	clock_gettime(CLOCK_MONOTONIC, &prog_start);

	int total_tasks_assigned = 0;
	int total_results_collected = 0;

	while (total_results_collected < total_tasks)
	{
		for (int i = 0; i < NUM_CORES; i++)
		{
			if (msg_num_cores[i] > 0)
			{
				collectResult(i);
				total_results_collected++;
			}
		}
		if (total_tasks_assigned < total_tasks)
		{
			int idle = findIdleCore();
			if (idle != -1)
			{
				assignTaskToCore(idle, total_tasks_assigned, max_bits);
				total_tasks_assigned++;
			}
		}
	}

	closeWriteEnds();
	reap();
	for (int i = 0; i < NUM_CORES; i++)
	{
		close(coreToMain[i][0]);
	}
	showResults();
	showStatistics(total_tasks);
	for (int i = 0; i < NUM_CORES; i++)
	{
		free(resultsPerCore[i]);
	}
	free(resultsPerCore);
	free(msg_num_cores);
	free(mainToCore);
	free(coreToMain);
	free(childProcessID);
	free(isCoreIdle);
	free(currentTask);
	free(resultCountPerCore);
	free(taskLog);
	return 0;
}
#endif