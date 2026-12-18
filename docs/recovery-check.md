# Durability and Recovery Verification

Tested: December 17, 2026
Tested by: Azizbek Qahramonov

## Test procedure

Build the project with make and run:

    bash tests/test_recovery.sh

The test creates an isolated temporary directory,
starts a server and worker, and submits three jobs.
The server is terminated with SIGKILL and restarted
using the same journal directory.

## Results

- T1-1 retained DONE 0 and its original output.
- T1-2 changed from RUNNING to QUEUED after restart.
- T1-3 remained QUEUED.
- Both pending jobs completed after restarting the worker.
- The next job received ID T1-4.
- All 15 recovery assertions passed.

## Journal excerpt

    STATE T1-2 1 0
    STATE T1-2 0 0
    STATE T1-2 1 0
    STATE T1-2 2 0

The journal confirms that the interrupted job was
restored to the queue and executed again successfully.

Recovery provides at-least-once execution.
Commands with side effects may execute more than once.
