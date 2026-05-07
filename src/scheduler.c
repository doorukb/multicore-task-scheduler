#include "scheduler.h"
#include <stdlib.h>
#include <time.h>

volatile sig_atomic_t msg_num_core0 = 0;
volatile sig_atomic_t msg_num_core1 = 0;
volatile sig_atomic_t msg_num_core2 = 0;

int mainToCore[NUM_CORES][2];
int coreToMain[NUM_CORES][2];
pid_t main_pid;
pid_t childProcessID[NUM_CORES];
int isCoreIdle[NUM_CORES];
int currentTask[NUM_CORES];
int *resultsPerCore[NUM_CORES];
int resultCountPerCore[NUM_CORES];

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

void signalHandlerCore_0(int sig)
{
	(void)sig;
	++msg_num_core0;
}

void signalHandlerCore_1(int sig)
{
	(void)sig;
	++msg_num_core1;
}

void signalHandlerCore_2(int sig)
{
	(void)sig;
	++msg_num_core2;
}

void registerSignalHandler(int coreIndex)
{
	struct sigaction sa;
	if (coreIndex == 0)
		sa.sa_handler = signalHandlerCore_0;
	else if (coreIndex == 1)
		sa.sa_handler = signalHandlerCore_1;
	else
		sa.sa_handler = signalHandlerCore_2;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;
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
		no_interrupt_sleep(1);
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

	if (coreIndex == 0)
		--msg_num_core0;
	else if (coreIndex == 1)
		--msg_num_core1;
	else
		--msg_num_core2;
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

void validateArguments(int argc, char *argv[], int *tasksDone, int *maxBits)
{
	if (argc != 3)
	{
		perror("Invalid input \n");
		exit(1);
	}
	*tasksDone = atoi(argv[1]);
	*maxBits = atoi(argv[2]);
	if (*tasksDone <= 0 || *maxBits <= 0)
	{
		perror("Error \n");
		exit(1);
	}
}

#ifndef TESTING
int main(int argc, char *argv[])
{

	int total_tasks;
	int max_bits;
	validateArguments(argc, argv, &total_tasks, &max_bits);
	srand((unsigned int)time(NULL));
	main_pid = getpid();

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
			printf("malloc failed \n");
			exit(1);
		}
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		createPipesForCore(i);
	}

	for (int i = 0; i < NUM_CORES; i++)
	{
		pid_t pid = fork();
		if (pid == -1)
		{
			printf("fork failed \n");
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

	int total_tasks_assigned = 0;
	int total_results_collected = 0;

	while (total_results_collected < total_tasks)
	{
		if (msg_num_core0 > 0)
		{
			collectResult(0);
			total_results_collected++;
		}
		if (msg_num_core1 > 0)
		{
			collectResult(1);
			total_results_collected++;
		}
		if (msg_num_core2 > 0)
		{
			collectResult(2);
			total_results_collected++;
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
	for (int i = 0; i < NUM_CORES; i++)
	{
		free(resultsPerCore[i]);
	}
	return 0;
}
