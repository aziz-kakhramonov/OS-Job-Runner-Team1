# Defence notes

## Demonstration

1. On both machines show `ip a` and `git log -1`. Build the submitted commit with `make`.
2. On VM 1 start `./server 5000 &` and save its PID with `S=$!`.
3. On VM 2 run `./worker SERVER_IP 5000 1 &` and save `W=$!`.
4. On VM 2, `C(){ ./client SERVER_IP 5000 "$@"; }` (replace SERVER_IP with the actual address). `A=$(C submit 'echo hello' 10)`; `C status "$A"`; `C fetch "$A"` after DONE.
5. `B=$(C submit 'sleep 4; echo recovered' 20)`; show RUNNING; on VM 1 `kill -KILL "$S"`; on VM 2 `kill -TERM "$W"; wait "$W"`.
6. On VM 1 restart `./server 5000 &` from the SAME directory. On VM 2 restart `./worker SERVER_IP 5000 1 &`. Show A remains DONE with output and B becomes DONE with recovered output. New IDs continue from the previous maximum.

## Questions to practise

- `fork` returns 0 in the child; the parent receives its PID. `execl` replaces the child with `/bin/sh -c command`.
- `dup2` sends both stdout and stderr to the same pipe; unused pipe ends are closed. CLOEXEC prevents accidental descriptor inheritance.
- `setpgid` creates a process group. `kill(-pid, SIGKILL)` targets that group, not just the shell. This is not a sandbox against programs deliberately escaping the group.
- `waitpid(..., WNOHANG)` collects exited children without blocking the worker. `WIFEXITED`/`WEXITSTATUS` and `WIFSIGNALED`/`WTERMSIG` distinguish outcomes. The recorded reason distinguishes timeout from cancel.
- The server's mutex protects job ownership, worker capacity, and journal order. Its per-connection threads allow a silent client to block only its own thread. `pthread_cond_timedwait` releases the mutex while waiting for cancellation confirmation.
- TCP is a byte stream: one send need not equal one recv. Lines delimit messages. `DATA n` is followed by exactly n bytes, so binary output and missing final newline work.
- `journal_append` calls fsync before applying a state. On replay, `replay`/`apply_state` reconstruct the table without appending duplicate records. Startup explicitly records requeue transitions for old RUNNING jobs.
- The journal ensures accepted IDs are recoverable, not exactly-once execution. `printf x >> payments.txt` could append twice after a crash; do not run side-effectful jobs without idempotency.
- Scheduling uses highest effective priority, oldest submission on ties. Aging raises an old job's priority to 9, preventing starvation when workers continue to finish jobs.
- The worker drains excess output but retains the first 64 KiB, avoiding a full pipe deadlock. It polls incomplete commands without blocking its timers.

## Before uploading

Registered team is Team 1; confirm official ownership and submission permission. Use real git history, run the tests on Ubuntu, run on two machines, book fair slot on eClass (by 18 December). Update report/README if configuration or owners change. Commit sources and report, push to a repository you control, and create a ZIP of that commit with `git archive --format=zip -o submission.zip HEAD` (run outside the repo or ignore the generated ZIP). Upload repo URL, ZIP and report PDF. Attend with camera on.
