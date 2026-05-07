Simulated Parallel Processing : Overview

--------------------------------------------------------------------------------------------------------------------------------


General Overview

When we execute the program, the main process (the scheduler) creates exactly three child processes as specified in the rubric, 
each representing one CPU core. Communication between the scheduler and each core happens thanks to the pair of pipes : one 
pipe carries tasks from the scheduler to the core, and the other pipe carries results back from the core tothe scheduler.
Therefore that should give gives six pipes in total.

In this program, the scheduler's job is to continuously find idle cores and assign them a task, as long as the program is 
running or all tasks are completed. Each task is described by a unique task ID and a randomly chosen max-bit n. The core 
receives a particular task as a formatted string, which will sleep for one second to simulate processing time, and then 
extracts the rightmost n bits of the task ID using a bitmask, and writes the integer result back through its result pipe. 
After writing the result, the core sends a signal to the scheduler to notify it that a result is waiting.

The program runs asynchronously, such that the scheduler never blocks waiting for a result- one task never waits a certain task
to be finished so it can be started. Instead, it runs a loop that both assigns new tasks to idle cores using a linear search 
and then checks whether any signal counters have been incremented by a signal handler. If it is the case that a counter is 
positive, the scheduler reads the result from that particular core's pipe and marks the core idle again.

After every task has been finally assigned and every result has been collected by the system, the program closes all 
write-ends of our pipes, signalling the core to exit its loop. The scheduler then reaps/kills all the zombies, closes the 
remaining pipe ends, prints the final results per core, and frees all allocated memory to prevent memory leaks. Finally
all completed tasks per core will be visible.


--------------------------------------------------------------------------------------------------------------------------------

Satisfied Requirements

Processes requirement : 

  Children correctly created :
    - Three child processes are created in the for loop using fork(). Each child calls closeUnusedPipeEnds_child() and then
      calls runCore(), which contains the entire core lifecycle. The child then respectively exits.

  Processes are reaped / zombies are killed:
    - reap() calls waitpid(childProcessID[i], NULL, 0) for each of the three cores respectively, killing all zombie processes
      before main() returns.

Pipes requirement : 

  Pipes are created to support two-way communication correctly :
    - createPipesForCore() creates two pipes for each core by calling mainToCore[coreIndex] and coreToMain[coreIndex], 
      representing a two way pipe. With three cores, that must give six pipes in total.

  The correponding ends of pipes are correctly closed in the clean-up stage : 
    - closeUnusedPipeEnds_child()closes the write end of mainToCore (child reads) and the read end of coreToMain (child writes). 
      It also closes all four ends of the other two cores' pipes. closeWriteEnds() closes the read end of mainToCore 
      (parent writes) and the write end of coreToMain (parent reads), called in the parent after each fork.

  All pipes are correctly closed in the cleanup :
    - closeWriteEnds() closes mainToCore[i][1] for all three cores. After reap() returns, main() closes coreToMain[i][0] 
      for all three cores.

  Correctly calls write function to send the data to the pipe. The data send is correctly formatted : 
    - assignTaskToCore() calls formatTaskMessage() (it builds the string that will be sent throught the pipe from a main process 
      to a core) to produce a signal string, then writes it with write(mainToCore[coreIndex][1], buffer, strlen(buffer) + 1).
      collectResult() reads the integer result and runCore() writes it as write(coreToMain[coreIndex][1], &result, sizeof(int), 
      which is an integer, not a string.

  Correctly call the read function to read data from the pipe : 
    - runCore() reads task messages using read(mainToCore[coreIndex][0], buffer, sizeof(buffer)) in a while loop.
      collectResult() reads results with read(coreToMain[coreIndex][0], &result, sizeof(int)), only called when the signal
      counter confirms that the data is present there.

  The core subprocess can detect the close of pipes and quit the status of the wait : 
    - In runCore(), we check if there is still readable data, using read(). When the scheduler closes the write end of 
      mainToCore, read() will return 0, and the condition now becomes false. In this case the loop exits, and the core prints 
      its exit message and calls exit(0).


Signals requirements : 

  Choose appropriate signals to register : 
    - I used signals SIGRTMIN for core 0, SIGRTMIN + 1 for core 1, and SIGRTMIN + 2 for core 2 because they can be queued 
      and they are time sensitive. This allows us to keep two signals even if two signals arrive simultaneously, which can 
      happen when multiple cores finish at the same time.

  Correctly use sigaction to register signal handlers : 
    - registerSignalHandler() builds the sigaction struct sa with the provided handler, calls sigemptyset() on sa_mask, sets 
      sa_flags to zero, and calls sigaction(SIGRTMIN + coreIndex, &sa, NULL). This is called for all three cores in the parent 
      after all forks have completed, effectively registering signal handlers.

  Signal handler should be correctly implemented. Its operation should keep atomic : 
    - Signal handlers for each specific core, which are signalHandlerCore_0, signalHandlerCore_1, signalHandlerCore_2, each 
      exactly does one same thing : incrementing the corresponding volatile sig_atomic_t variable we defined at the start of
      the prgram, and this is the asynchronous way to do it and is safe.
      
  Use the proper type of global variable as the indicator of new results : 
    - We define the global variables msg_num_core0, msg_num_core1, and msg_num_core2 are all declared as volatile sig_atomic_t 
      as prompted respectively in the specifications, indicating that a value of a variable can change any time, preventing
      the compiler from 'caching' the value of the variable.

  Signal should be properly sent out before a message is sent out :
    To properly send signals before a message is sent, in runCore(), we use write() to write to the result pipe first, and
    then kill() is called immediately after. This will guarantee that when the scheduler's signal handler executes and the 
    main loop calls collectResults() to obtains the results of completed tasks, the data will already be waiting in the pipe.


Other requirements : 

  Implement the command line arguments to allow user to control the number of total tasks and extracting bits : 
    - When the program starts in main, validateArds() starts with checking whether argc == 3, and then it parses argv[1] as 
      total_tasks and argv[2] as max_bits using atoi() (which converts a string representation of a number into integer), and 
      then exits. If either of them is missing or nonpositive, it throws and error.

  The program prints properly formatted outputs as the requirement without missing any message at the end of the program : 
    - showResults() and other print statements I have carefully implemented prints one line per core in the format respectively, 
      as well as other procedures that was done- such as whether tasks are assigned, tasks are finished, etc. This is also a 
      good way to see if our program is working as intended, and then messages are flushed.

---------------------------------------------------------------------------------------------------------------------------------
