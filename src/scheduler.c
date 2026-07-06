#include "scheduler.h"
#include <stdlib.h>
#include <time.h>

int NUM_CORES = 0;
volatile sig_atomic_t *msg_num_cores = NULL;
volatile sig_atomic_t g_shutdown_requested = 0;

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

int g_min_cores = 0;
int g_max_cores = 0;
CoreSlot *g_cores = NULL;
int g_core_capacity = 0;

int g_next_task_id = 0;
int g_tasks_submitted = 0;
int g_scale_up_count = 0;
int g_scale_down_count = 0;

static struct timespec g_run_start;
static struct timespec g_run_end;
static int g_queue_empty_ticks = 0;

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

	if (taskLog)
	{
		clock_gettime(CLOCK_MONOTONIC, &taskLog[t.taskID].enqueuedAt);
		taskLog[t.taskID].taskID = t.taskID;
		taskLog[t.taskID].type = t.type;
		taskLog[t.taskID].n = t.n;
	}
	g_tasks_submitted++;
}

int dequeue(TaskQueue *q, Task *out)
{
	if (q->count == 0)
		return 0;

	if (g_policy == POLICY_PRIORITY)
	{
		int best = q->head;
		int idx = (q->head + 1) % q->capacity;
		for (int i = 1; i < q->count; i++)
		{
			if (q->tasks[idx].priority < q->tasks[best].priority)
				best = idx;
			idx = (idx + 1) % q->capacity;
		}
		*out = q->tasks[best];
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

/* Close a pipe fd tracked in the shared arrays and mark the slot invalid.
 * The sentinel matters: the parent closes its unused ends but the array
 * slots kept the stale numbers, and once the kernel reused those numbers
 * for a newly spawned core's pipes, the next forked child "closing the
 * other cores' fds" was really closing its *own* pipes. It then read EOF,
 * exited, and the scheduler died of SIGPIPE assigning work to it. */
static void close_fd(int *fd)
{
	if (*fd >= 0)
	{
		close(*fd);
		*fd = -1;
	}
}

void closeUnusedPipeEnds_child(int coreIndex)
{
	close_fd(&mainToCore[coreIndex][1]);
	close_fd(&coreToMain[coreIndex][0]);
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (i != coreIndex && g_cores[i].active)
		{
			close_fd(&mainToCore[i][0]);
			close_fd(&mainToCore[i][1]);
			close_fd(&coreToMain[i][0]);
			close_fd(&coreToMain[i][1]);
		}
	}
}

void closeUnusedPipeEnds_parent(int coreIndex)
{
	close_fd(&mainToCore[coreIndex][0]);
	close_fd(&coreToMain[coreIndex][1]);
}

void signalHandlerCore(int sig, siginfo_t *info, void *ucontext)
{
	(void)info;
	(void)ucontext;
	int coreIndex = sig - SIGRTMIN;
	msg_num_cores[coreIndex]++;
}

void signalHandlerShutdown(int sig)
{
	(void)sig;
	g_shutdown_requested = 1;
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

void registerShutdownHandler(void)
{
	struct sigaction sa;
	sa.sa_handler = signalHandlerShutdown;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;
	if (sigaction(SIGINT, &sa, NULL) == -1)
	{
		perror("error : sigaction SIGINT failed.\n");
		exit(1);
	}
	if (sigaction(SIGTERM, &sa, NULL) == -1)
	{
		perror("error : sigaction SIGTERM failed.\n");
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

int rotateLeft(int taskID, int n)
{
	unsigned int v = (unsigned int)taskID;
	unsigned int shift = (unsigned int)(n % 32);
	if (shift == 0)
		return (int)v;
	return (int)((v << shift) | (v >> (32u - shift)));
}

int countLeadingZeros(int x)
{
	unsigned int v = (unsigned int)x;
	if (v == 0u)
		return 32;
	int count = 0;
	for (int i = 31; i >= 0; i--)
	{
		if ((v >> (unsigned int)i) & 1u)
			break;
		count++;
	}
	return count;
}

static int taskSleepSeconds(TaskType type)
{
	switch (type)
	{
	case TASK_ROTATE_LEFT:
		return 2;
	case TASK_CLZ:
		return 1;
	default:
		return 1;
	}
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
	const char *type_names[] = {
		"extract_bits", "popcount", "parity", "reverse_bits", "rotate_left", "clz"};

	while ((bytes = read(mainToCore[coreIndex][0], buffer, sizeof(buffer))) > 0)
	{
		int taskID, n, type;
		parseTaskMessage(buffer, &taskID, &n, &type);
		int type_idx = type;
		if (type_idx < 0 || type_idx >= NUM_TASK_TYPES)
			type_idx = 0;
		printf("Core %d received task %d (%s, n=%d)\n",
			   coreIndex, taskID, type_names[type_idx], n);
		fflush(stdout);
		no_interrupt_sleep(taskSleepSeconds((TaskType)type));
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
		case TASK_ROTATE_LEFT:
			result = rotateLeft(taskID, n);
			break;
		case TASK_CLZ:
			result = countLeadingZeros(taskID);
			break;
		default:
			result = extractBits(taskID, n);
			break;
		}
		printf("Core %d finished task %d, result = %d\n", coreIndex, taskID, result);
		fflush(stdout);
		if (write(coreToMain[coreIndex][1], &result, sizeof(int)) == -1)
			break; /* parent is gone; shut this core down */
		kill(main_pid, SIGRTMIN + coreIndex);
	}
	printf("Core %d's pipe is now closed\n", coreIndex);
	fflush(stdout);
	close_fd(&mainToCore[coreIndex][0]);
	close_fd(&coreToMain[coreIndex][1]);
	exit(0);
}

int countActiveCores(void)
{
	int count = 0;
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (g_cores[i].active)
			count++;
	}
	return count;
}

int findIdleCore(void)
{
	if (g_policy == POLICY_ROUND_ROBIN)
	{
		for (int i = 0; i < g_core_capacity; i++)
		{
			int idx = (g_rr_next + i) % g_core_capacity;
			if (g_cores[idx].active && isCoreIdle[idx])
			{
				g_rr_next = (idx + 1) % g_core_capacity;
				return idx;
			}
		}
		return -1;
	}
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (g_cores[i].active && isCoreIdle[i])
			return i;
	}
	return -1;
}

int shouldScaleUp(int queue_depth)
{
	int active = countActiveCores();
	return queue_depth > active * SCALE_UP_THRESHOLD && active < g_max_cores;
}

int shouldScaleDown(int queue_depth, int empty_ticks)
{
	if (queue_depth > 0)
		return 0;
	if (empty_ticks < SCALE_DOWN_EMPTY_TICKS)
		return 0;
	if (countActiveCores() <= g_min_cores)
		return 0;
	for (int i = g_core_capacity - 1; i >= g_min_cores; i--)
	{
		if (g_cores[i].active && isCoreIdle[i])
			return 1;
	}
	return 0;
}

int findRetireCandidate(void)
{
	for (int i = g_core_capacity - 1; i >= g_min_cores; i--)
	{
		if (g_cores[i].active && isCoreIdle[i])
			return i;
	}
	return -1;
}

void spawnCore(int index)
{
	if (index < 0 || index >= g_core_capacity)
	{
		fprintf(stderr, "spawnCore: invalid index %d\n", index);
		exit(1);
	}
	if (g_cores[index].active)
		return;

	createPipesForCore(index);

	/* Flush stdio before forking: with output piped (fully buffered),
	 * the child inherits any pending buffer and replays it on its first
	 * flush - the startup banner used to appear once per spawned core. */
	fflush(stdout);
	fflush(stderr);

	pid_t pid = fork();
	if (pid == -1)
	{
		fprintf(stderr, "fork failed\n");
		exit(1);
	}
	else if (pid == 0)
	{
		closeUnusedPipeEnds_child(index);
		runCore(index);
	}

	childProcessID[index] = pid;
	g_cores[index].active = 1;
	g_cores[index].pid = pid;
	g_cores[index].isIdle = 1;
	g_cores[index].currentTask = -1;
	g_cores[index].resultCount = 0;
	isCoreIdle[index] = 1;
	currentTask[index] = -1;
	resultCountPerCore[index] = 0;

	closeUnusedPipeEnds_parent(index);
	registerSignalHandler(index);

	NUM_CORES = countActiveCores();
	g_scale_up_count++;
	printf("[scale] spawned core %d (active=%d/%d, pid=%d)\n",
	       index, NUM_CORES, g_max_cores, (int)pid);
	fflush(stdout);
}

void retireCore(int index)
{
	if (index < g_min_cores || index >= g_core_capacity || !g_cores[index].active)
		return;
	if (!isCoreIdle[index])
		return;

	printf("[scale] retiring core %d (pid=%d)\n", index, (int)g_cores[index].pid);
	fflush(stdout);

	close_fd(&mainToCore[index][1]);
	waitpid(g_cores[index].pid, NULL, 0);
	close_fd(&coreToMain[index][0]);

	g_cores[index].active = 0;
	g_cores[index].pid = 0;
	g_cores[index].isIdle = 0;
	isCoreIdle[index] = 0;

	NUM_CORES = countActiveCores();
	g_scale_down_count++;
	printf("[scale] retired core %d (active=%d/%d)\n", index, NUM_CORES, g_max_cores);
	fflush(stdout);
}

void maybeAutoScale(void)
{
	if (g_shutdown_requested)
		return;

	if (shouldScaleUp(g_queue.count))
	{
		for (int i = 0; i < g_core_capacity; i++)
		{
			if (!g_cores[i].active)
			{
				spawnCore(i);
				return;
			}
		}
	}

	if (g_queue.count == 0)
		g_queue_empty_ticks++;
	else
		g_queue_empty_ticks = 0;

	if (shouldScaleDown(g_queue.count, g_queue_empty_ticks))
	{
		int candidate = findRetireCandidate();
		if (candidate != -1)
			retireCore(candidate);
	}
}

Task makeRandomTask(int task_id, int max_bits)
{
	Task t;
	t.taskID = task_id;
	t.n = rand() % max_bits + 1;
	t.priority = rand() % 10;
	t.type = (TaskType)(rand() % NUM_TASK_TYPES);
	return t;
}

void streamEnqueueNext(int total_tasks, int max_bits)
{
	if (g_shutdown_requested)
		return;
	while (g_next_task_id < total_tasks && g_queue.count < STREAM_HIGH_WATER)
	{
		Task t = makeRandomTask(g_next_task_id, max_bits);
		enqueue(&g_queue, t);
		g_next_task_id++;
	}
}

void assignTaskToCore(int coreIndex, Task t)
{
	char buffer[64];
	formatTaskMessage(buffer, sizeof(buffer), t.taskID, t.n, (int)t.type);
	printf("Assigning task %d (type %d, priority %d) to core %d\n",
	       t.taskID, (int)t.type, t.priority, coreIndex);
	fflush(stdout);
	if (write(mainToCore[coreIndex][1], buffer, strlen(buffer) + 1) == -1)
	{
		/* The core died underneath us: requeue the task and retire the
		 * slot instead of losing work (SIGPIPE itself is ignored). */
		perror("assignTaskToCore: write");
		enqueue(&g_queue, t);
		g_cores[coreIndex].active = 0;
		isCoreIdle[coreIndex] = 0;
		NUM_CORES = countActiveCores();
		return;
	}
	isCoreIdle[coreIndex] = 0;
	currentTask[coreIndex] = t.taskID;
	g_cores[coreIndex].isIdle = 0;
	g_cores[coreIndex].currentTask = t.taskID;

	taskLog[t.taskID].taskID = t.taskID;
	taskLog[t.taskID].coreIndex = coreIndex;
	taskLog[t.taskID].type = t.type;
	taskLog[t.taskID].n = t.n;
	clock_gettime(CLOCK_MONOTONIC, &taskLog[t.taskID].assignedAt);
}

void collectResult(int coreIndex)
{
	int result;
	if (read(coreToMain[coreIndex][0], &result, sizeof(int)) != (ssize_t)sizeof(int))
	{
		fprintf(stderr, "collectResult: short read from core %d\n", coreIndex);
		--msg_num_cores[coreIndex];
		return;
	}
	int taskID = currentTask[coreIndex];
	int index = resultCountPerCore[coreIndex];
	resultsPerCore[coreIndex][index] = result;
	resultCountPerCore[coreIndex]++;
	g_cores[coreIndex].resultCount++;

	taskLog[taskID].result = result;
	clock_gettime(CLOCK_MONOTONIC, &taskLog[taskID].completedAt);

	printf("Collected result %d for task %d from core %d \n", result, taskID, coreIndex);
	fflush(stdout);

	--msg_num_cores[coreIndex];
	isCoreIdle[coreIndex] = 1;
	g_cores[coreIndex].isIdle = 1;
}

static int anyCoreBusy(void)
{
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (g_cores[i].active && !isCoreIdle[i])
			return 1;
	}
	return 0;
}

void closeWriteEnds(void)
{
	printf("\n");
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (!g_cores[i].active)
			continue;
		printf("Closing write end of core %d \n", i);
		fflush(stdout);
		close_fd(&mainToCore[i][1]);
	}
	printf("\n");
}

void reap(void)
{
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (g_cores[i].active)
			waitpid(childProcessID[i], NULL, 0);
	}
}

void showResults(void)
{
	printf("\n");
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (!g_cores[i].active && resultCountPerCore[i] == 0)
			continue;
		printf("Core %d : ", i);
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

static int cmp_double(const void *a, const void *b)
{
	double da = *(const double *)a;
	double db = *(const double *)b;
	if (da < db)
		return -1;
	if (da > db)
		return 1;
	return 0;
}

static double percentile_value(double *values, int count, double pct)
{
	if (count <= 0)
		return 0.0;
	qsort(values, (size_t)count, sizeof(double), cmp_double);
	int idx = (int)((pct / 100.0) * (double)(count - 1) + 0.5);
	if (idx < 0)
		idx = 0;
	if (idx >= count)
		idx = count - 1;
	return values[idx];
}

#ifdef TESTING
double test_percentile(double *values, int count, double pct)
{
	return percentile_value(values, count, pct);
}

double test_queue_wait_seconds(const TaskRecord *rec)
{
	return timespec_diff_seconds(rec->enqueuedAt, rec->assignedAt);
}
#endif

void showStatistics(int total_tasks)
{
	const char *type_names[] = {
		"extract_bits", "popcount", "parity", "reverse_bits", "rotate_left", "clz"};
	double total_elapsed = timespec_diff_seconds(g_run_start, g_run_end);

	printf("\n=== Statistics ===\n");
	printf("Total tasks completed : %d\n", total_tasks);
	printf("Wall-clock time        : %.3f s\n", total_elapsed);
	if (total_elapsed > 0.0)
		printf("Throughput              : %.2f tasks/s\n", (double)total_tasks / total_elapsed);

	double total_latency = 0.0;
	double max_latency = 0.0;
	double total_queue_wait = 0.0;
	double max_queue_wait = 0.0;
	int type_counts[NUM_TASK_TYPES] = {0};
	double type_latency_sum[NUM_TASK_TYPES] = {0};
	double *latencies = NULL;

	if (total_tasks > 0)
		latencies = malloc((size_t)total_tasks * sizeof(double));

	for (int i = 0; i < total_tasks; i++)
	{
		double latency = timespec_diff_seconds(taskLog[i].assignedAt, taskLog[i].completedAt);
		double queue_wait = timespec_diff_seconds(taskLog[i].enqueuedAt, taskLog[i].assignedAt);
		if (latencies)
			latencies[i] = latency;
		total_latency += latency;
		total_queue_wait += queue_wait;
		if (latency > max_latency)
			max_latency = latency;
		if (queue_wait > max_queue_wait)
			max_queue_wait = queue_wait;
		if (taskLog[i].type >= 0 && taskLog[i].type < NUM_TASK_TYPES)
		{
			type_counts[taskLog[i].type]++;
			type_latency_sum[taskLog[i].type] += latency;
		}
	}

	if (total_tasks > 0)
	{
		printf("Average task latency    : %.3f s\n", total_latency / total_tasks);
		printf("Max task latency        : %.3f s\n", max_latency);
		printf("Average queue wait      : %.3f s\n", total_queue_wait / total_tasks);
		printf("Max queue wait          : %.3f s\n", max_queue_wait);
		if (latencies)
		{
			printf("p50 task latency        : %.3f s\n", percentile_value(latencies, total_tasks, 50.0));
			printf("p95 task latency        : %.3f s\n", percentile_value(latencies, total_tasks, 95.0));
		}
	}

	printf("\nScaling summary:\n");
	printf("  Min / max cores       : %d / %d\n", g_min_cores, g_max_cores);
	printf("  Final active cores    : %d\n", countActiveCores());
	printf("  Scale-up events       : %d\n", g_scale_up_count);
	printf("  Scale-down events     : %d\n", g_scale_down_count);

	printf("\nPer-core utilization:\n");
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (resultCountPerCore[i] == 0 && !g_cores[i].active)
			continue;
		double pct = total_tasks > 0 ? 100.0 * (double)resultCountPerCore[i] / (double)total_tasks : 0.0;
		printf("  Core %d : %d tasks (%.1f%%)%s\n", i, resultCountPerCore[i], pct,
		       g_cores[i].active ? "" : " [retired]");
	}

	printf("\nPer-task-type breakdown:\n");
	for (int t = 0; t < NUM_TASK_TYPES; t++)
	{
		double avg_lat = type_counts[t] > 0 ? type_latency_sum[t] / (double)type_counts[t] : 0.0;
		printf("  %-13s: %d (avg latency %.3f s)\n", type_names[t], type_counts[t], avg_lat);
	}

	free(latencies);
}

void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits,
					   int *minCores, int *maxCores, SchedulingPolicy *policy)
{
	if (argc != 6)
	{
		fprintf(stderr,
				"Usage: %s <num_tasks> <max_bits> <min_cores> <max_cores> <policy>\n"
				"  policy: fifo | priority | rr\n",
				argv[0]);
		exit(1);
	}
	*tasksDone = atoi(argv[1]);
	*maxBits = atoi(argv[2]);
	*minCores = atoi(argv[3]);
	*maxCores = atoi(argv[4]);
	if (*tasksDone <= 0 || *maxBits <= 0 || *minCores <= 0 || *maxCores <= 0)
	{
		fprintf(stderr, "Error: all numeric arguments must be positive integers\n");
		exit(1);
	}
	if (*minCores > *maxCores)
	{
		fprintf(stderr, "Error: min_cores cannot exceed max_cores\n");
		exit(1);
	}
	int maxRtSigs = SIGRTMAX - SIGRTMIN + 1;
	if (*maxCores > maxRtSigs)
	{
		fprintf(stderr, "Error: max_cores cannot exceed %d (available RT signals)\n", maxRtSigs);
		exit(1);
	}
	if (strcmp(argv[5], "priority") == 0)
		*policy = POLICY_PRIORITY;
	else if (strcmp(argv[5], "rr") == 0)
		*policy = POLICY_ROUND_ROBIN;
	else
		*policy = POLICY_FIFO;
}

static int runComplete(int total_results_collected, int total_tasks)
{
	if (g_shutdown_requested)
	{
		return total_results_collected >= g_tasks_submitted &&
		       g_queue.count == 0 && !anyCoreBusy();
	}
	return total_results_collected >= total_tasks;
}

#ifndef TESTING
int main(int argc, char *argv[])
{
	int total_tasks;
	int max_bits;
	SchedulingPolicy policy;
	validateArguments(argc, argv, &total_tasks, &max_bits, &g_min_cores, &g_max_cores, &policy);
	g_core_capacity = g_max_cores;
	g_policy = policy;
	srand((unsigned int)time(NULL));
	main_pid = getpid();
	signal(SIGPIPE, SIG_IGN); /* dead cores surface as EPIPE on write */

	msg_num_cores = calloc((size_t)g_core_capacity, sizeof(sig_atomic_t));
	mainToCore = calloc((size_t)g_core_capacity, sizeof(*mainToCore));
	coreToMain = calloc((size_t)g_core_capacity, sizeof(*coreToMain));
	childProcessID = calloc((size_t)g_core_capacity, sizeof(pid_t));
	isCoreIdle = calloc((size_t)g_core_capacity, sizeof(int));
	currentTask = calloc((size_t)g_core_capacity, sizeof(int));
	resultsPerCore = calloc((size_t)g_core_capacity, sizeof(int *));
	resultCountPerCore = calloc((size_t)g_core_capacity, sizeof(int));
	g_cores = calloc((size_t)g_core_capacity, sizeof(CoreSlot));

	if (!msg_num_cores || !mainToCore || !coreToMain || !childProcessID ||
		!isCoreIdle || !currentTask || !resultsPerCore || !resultCountPerCore || !g_cores)
	{
		fprintf(stderr, "malloc failed\n");
		exit(1);
	}
	/* pipe fds start as "not a descriptor", never as fd 0 (stdin) */
	for (int i = 0; i < g_core_capacity; i++)
	{
		mainToCore[i][0] = mainToCore[i][1] = -1;
		coreToMain[i][0] = coreToMain[i][1] = -1;
	}


	for (int i = 0; i < g_core_capacity; i++)
	{
		isCoreIdle[i] = 0;
		resultCountPerCore[i] = 0;
		g_cores[i].active = 0;
		g_cores[i].results = NULL;
		resultsPerCore[i] = malloc((size_t)total_tasks * sizeof(int));
		if (!resultsPerCore[i])
		{
			fprintf(stderr, "malloc failed\n");
			exit(1);
		}
		g_cores[i].results = resultsPerCore[i];
	}

	initQueue(&g_queue, total_tasks);
	taskLog = calloc((size_t)total_tasks, sizeof(TaskRecord));
	if (!taskLog)
	{
		fprintf(stderr, "malloc failed\n");
		exit(1);
	}

	const char *policy_name[] = {"FIFO", "PRIORITY", "ROUND_ROBIN"};
	printf("Scheduling policy: %s\n", policy_name[g_policy]);
	printf("Core pool: min=%d max=%d (auto-scale)\n\n", g_min_cores, g_max_cores);

	registerShutdownHandler();

	for (int i = 0; i < g_min_cores; i++)
		spawnCore(i);

	int initial_burst = total_tasks < STREAM_INITIAL_BURST ? total_tasks : STREAM_INITIAL_BURST;
	for (int i = 0; i < initial_burst; i++)
	{
		Task t = makeRandomTask(g_next_task_id, max_bits);
		enqueue(&g_queue, t);
		g_next_task_id++;
	}

	int total_results_collected = 0;

	clock_gettime(CLOCK_MONOTONIC, &g_run_start);
	while (!runComplete(total_results_collected, total_tasks))
	{
		for (int i = 0; i < g_core_capacity; i++)
		{
			if (g_cores[i].active && msg_num_cores[i] > 0)
			{
				collectResult(i);
				total_results_collected++;
			}
		}

		streamEnqueueNext(total_tasks, max_bits);
		maybeAutoScale();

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

	if (g_shutdown_requested)
		printf("\nGraceful shutdown complete.\n");

	closeWriteEnds();
	reap();
	for (int i = 0; i < g_core_capacity; i++)
	{
		if (g_cores[i].active)
			close_fd(&coreToMain[i][0]);
	}
	showResults();
	showStatistics(total_results_collected);
	for (int i = 0; i < g_core_capacity; i++)
		free(resultsPerCore[i]);
	free(resultsPerCore);
	free((void *)msg_num_cores);
	free(mainToCore);
	free(coreToMain);
	free(childProcessID);
	free(isCoreIdle);
	free(currentTask);
	free(resultCountPerCore);
	free(g_cores);
	freeQueue(&g_queue);
	free(taskLog);
	return 0;
}
#endif