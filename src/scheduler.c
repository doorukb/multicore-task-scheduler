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

SchedulingPolicy g_policy = POLICY_FIFO;
int g_rr_next = 0;
TaskQueue g_queue = {NULL, 0, 0, 0, 0};
TaskRecord *taskLog = NULL;
static struct timespec g_run_start;
static struct timespec g_run_end;

void initQueue(TaskQueue *q, int capacity)
{
	q->tasks = malloc((size_t)capacity * sizeof(Task));
	q->head = 0;
	q->tail = 0;
	q->count = 0;
	q->capacity = capacity;
}

void enqueue(TaskQueue *q, Task t)
{
	q->tasks[q->tail] = t;
	q->tail = (q->tail + 1) % q->capacity;
	q->count++;
}

int dequeue(TaskQueue *q, Task *out)
{
	if (q->count == 0)
		return 0;

	if (g_policy == POLICY_PRIORITY)
	{
		/* Find the task with the lowest priority value (highest priority) */
		int best = q->head;
		int idx = (q->head + 1) % q->capacity;
		for (int i = 1; i < q->count; i++)
		{
			if (q->tasks[idx].priority < q->tasks[best].priority)
				best = idx;
			idx = (idx + 1) % q->capacity;
		}
		*out = q->tasks[best];
		/* Shift remaining elements to fill the gap */
		int cur = best;
		int next = (best + 1) % q->capacity;
		for (int i = 0; i < q->count - 1; i++)
		{
			q->tasks[cur] = q->tasks[next];
			cur = (cur + 1) % q->capacity;
			next = (next + 1) % q->capacity;
		}
		q->tail = (q->tail - 1 + q->capacity) % q->capacity;
	}
	else
	{
		/* FIFO and ROUND_ROBIN both take from the head */
		*out = q->tasks[q->head];
		q->head = (q->head + 1) % q->capacity;
	}

	q->count--;
	return 1;
}

void freeQueue(TaskQueue *q)
{
	free(q->tasks);
	q->tasks = NULL;
	q->head = 0;
	q->tail = 0;
	q->count = 0;
	q->capacity = 0;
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

int popcount(int x)
{
	int count = 0;
	unsigned int v = (unsigned int)x;
	while (v)
	{
		count += (int)(v & 1u);
		v >>= 1;
	}
	return count;
}

int parity(int x)
{
	return popcount(x) & 1;
}

int reverseBits(int x, int bits)
{
	unsigned int v = (unsigned int)x;
	unsigned int result = 0;
	for (int i = 0; i < bits; i++)
	{
		result = (result << 1) | (v & 1u);
		v >>= 1;
	}
	return (int)result;
}

void formatTaskMessage(char *buffer, int size, int taskID, int n, int type)
{
	snprintf(buffer, size, "%d_%d_%d", taskID, n, type);
}

void parseTaskMessage(char *message, int *taskIdOut, int *n, int *typeOut)
{
	sscanf(message, "%d_%d_%d", taskIdOut, n, typeOut);
}

void runCore(int coreIndex)
{
	char buffer[64];
	ssize_t bytes;
	while ((bytes = read(mainToCore[coreIndex][0], buffer, sizeof(buffer))) > 0)
	{
		int taskID, n, type;
		parseTaskMessage(buffer, &taskID, &n, &type);
		const char *type_names[] = {"extract_bits", "popcount", "parity", "reverse_bits"};
		printf("Core %d received task %d (%s, n=%d)\n",
			   coreIndex, taskID, type_names[type & 3], n);
		fflush(stdout);
		no_interrupt_sleep(1);
		int result;
		switch (type)
		{
		case TASK_POPCOUNT:
			result = popcount(taskID);
			break;
		case TASK_PARITY:
			result = parity(taskID);
			break;
		case TASK_BIT_REVERSE:
			result = reverseBits(taskID, n);
			break;
		default:
			result = extractBits(taskID, n);
			break;
		}
		printf("Core %d finished task %d, result = %d\n", coreIndex, taskID, result);
		fflush(stdout);
		write(coreToMain[coreIndex][1], &result, sizeof(int));
		kill(main_pid, SIGRTMIN + coreIndex);
	}
	printf("Core %d's pipe is now closed\n", coreIndex);
	fflush(stdout);
	close(mainToCore[coreIndex][0]);
	close(coreToMain[coreIndex][1]);
	exit(0);
}

int findIdleCore(void)
{
	if (g_policy == POLICY_ROUND_ROBIN)
	{
		/* Scan starting from the round-robin cursor, wrap around */
		for (int i = 0; i < NUM_CORES; i++)
		{
			int idx = (g_rr_next + i) % NUM_CORES;
			if (isCoreIdle[idx])
			{
				g_rr_next = (idx + 1) % NUM_CORES;
				return idx;
			}
		}
		return -1;
	}
	/* FIFO and PRIORITY: plain first-idle scan */
	for (int i = 0; i < NUM_CORES; i++)
	{
		if (isCoreIdle[i])
			return i;
	}
	return -1;
}

void assignTaskToCore(int coreIndex, Task t)
{
	char buffer[64];
	formatTaskMessage(buffer, sizeof(buffer), t.taskID, t.n, (int)t.type);
	printf("Assigning task %d (type %d, priority %d) to core %d\n",
	       t.taskID, (int)t.type, t.priority, coreIndex);
	fflush(stdout);
	write(mainToCore[coreIndex][1], buffer, strlen(buffer) + 1);
	isCoreIdle[coreIndex] = 0;
	currentTask[coreIndex] = t.taskID;

	taskLog[t.taskID].taskID = t.taskID;
	taskLog[t.taskID].coreIndex = coreIndex;
	taskLog[t.taskID].type = t.type;
	taskLog[t.taskID].n = t.n;
	clock_gettime(CLOCK_MONOTONIC, &taskLog[t.taskID].assignedAt);
}

void collectResult(int coreIndex)
{
	int result;
	read(coreToMain[coreIndex][0], &result, sizeof(int));
	int taskID = currentTask[coreIndex];
	int index = resultCountPerCore[coreIndex];
	resultsPerCore[coreIndex][index] = result;
	resultCountPerCore[coreIndex]++;

	taskLog[taskID].result = result;
	clock_gettime(CLOCK_MONOTONIC, &taskLog[taskID].completedAt);

	printf("Collected result %d for task %d from core %d \n", result, taskID, coreIndex);
	fflush(stdout);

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

static double timespec_diff_seconds(struct timespec start, struct timespec end)
{
	return (double)(end.tv_sec - start.tv_sec) +
	       (double)(end.tv_nsec - start.tv_nsec) / 1e9;
}

/* Prints wall-clock throughput plus per-core and per-task-type breakdowns,
 * built from the assignedAt/completedAt timestamps assignTaskToCore() and
 * collectResult() record into taskLog as the run progresses. */
void showStatistics(int total_tasks)
{
	const char *type_names[] = {"extract_bits", "popcount", "parity", "reverse_bits"};
	double total_elapsed = timespec_diff_seconds(g_run_start, g_run_end);

	printf("\n=== Statistics ===\n");
	printf("Total tasks completed : %d\n", total_tasks);
	printf("Wall-clock time        : %.3f s\n", total_elapsed);
	if (total_elapsed > 0.0)
	{
		printf("Throughput              : %.2f tasks/s\n", (double)total_tasks / total_elapsed);
	}

	double total_latency = 0.0;
	double max_latency = 0.0;
	int type_counts[4] = {0, 0, 0, 0};

	for (int i = 0; i < total_tasks; i++)
	{
		double latency = timespec_diff_seconds(taskLog[i].assignedAt, taskLog[i].completedAt);
		total_latency += latency;
		if (latency > max_latency)
		{
			max_latency = latency;
		}
		if (taskLog[i].type >= 0 && taskLog[i].type < 4)
		{
			type_counts[taskLog[i].type]++;
		}
	}

	if (total_tasks > 0)
	{
		printf("Average task latency    : %.3f s\n", total_latency / total_tasks);
		printf("Max task latency        : %.3f s\n", max_latency);
	}

	printf("\nPer-core utilization:\n");
	for (int i = 0; i < NUM_CORES; i++)
	{
		double pct = total_tasks > 0 ? 100.0 * (double)resultCountPerCore[i] / (double)total_tasks : 0.0;
		printf("  Core %d : %d tasks (%.1f%%)\n", i, resultCountPerCore[i], pct);
	}

	printf("\nPer-task-type breakdown:\n");
	for (int t = 0; t < 4; t++)
	{
		printf("  %-13s: %d\n", type_names[t], type_counts[t]);
	}
}

void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits,
					   int *numCores, SchedulingPolicy *policy)
{
	if (argc != 5)
	{
		fprintf(stderr,
				"Usage: %s <num_tasks> <max_bits> <num_cores> <policy>\n"
				"  policy: fifo | priority | rr\n",
				argv[0]);
		exit(1);
	}
	*tasksDone = atoi(argv[1]);
	*maxBits = atoi(argv[2]);
	*numCores = atoi(argv[3]);
	if (*tasksDone <= 0 || *maxBits <= 0 || *numCores <= 0)
	{
		fprintf(stderr, "Error: num_tasks, max_bits, and num_cores must be positive integers\n");
		exit(1);
	}
	int maxRtSigs = SIGRTMAX - SIGRTMIN + 1;
	if (*numCores > maxRtSigs)
	{
		fprintf(stderr, "Error: num_cores cannot exceed %d (available RT signals)\n", maxRtSigs);
		exit(1);
	}
	if (strcmp(argv[4], "priority") == 0)
		*policy = POLICY_PRIORITY;
	else if (strcmp(argv[4], "rr") == 0)
		*policy = POLICY_ROUND_ROBIN;
	else
		*policy = POLICY_FIFO;
}

#ifndef TESTING
int main(int argc, char *argv[])
{
	int total_tasks;
	int max_bits;
	int num_cores;
	SchedulingPolicy policy;
	validateArguments(argc, argv, &total_tasks, &max_bits, &num_cores, &policy);
	NUM_CORES = num_cores;
	g_policy = policy;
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

	/* Populate the task queue before any forking */
	initQueue(&g_queue, total_tasks);
	const char *policy_name[] = {"FIFO", "PRIORITY", "ROUND_ROBIN"};
	printf("Scheduling policy: %s\n\n", policy_name[g_policy]);
	for (int i = 0; i < total_tasks; i++)
	{
		Task t;
		t.taskID   = i;
		t.n        = rand() % max_bits + 1;
		t.priority = rand() % 10;
		t.type     = (TaskType)(rand() % 4);
		enqueue(&g_queue, t);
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

	int total_results_collected = 0;

	clock_gettime(CLOCK_MONOTONIC, &g_run_start);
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
		if (g_queue.count > 0)
		{
			int idle = findIdleCore();
			if (idle != -1)
			{
				Task t;
				dequeue(&g_queue, &t);
				assignTaskToCore(idle, t);
			}
		}
	}

	clock_gettime(CLOCK_MONOTONIC, &g_run_end);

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
	free((void *)msg_num_cores); /* volatile sig_atomic_t* -> void*: fine, free() only cares about the address */
	free(mainToCore);
	free(coreToMain);
	free(childProcessID);
	free(isCoreIdle);
	free(currentTask);
	free(resultCountPerCore);
	freeQueue(&g_queue);
	free(taskLog);
	return 0;
}
#endif