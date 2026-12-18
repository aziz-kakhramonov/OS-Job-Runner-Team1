# Distributed Job Runner
SOC 3010 Operating Systems — Inha University in Tashkent, Fall 2026

**Team:** Section 004, Team 1 (T1).

Final integration: December 18, 2026.

The initial implementation and environment setup were
coordinated by Azizbek Qahramonov. Asilbek Yo'ldoshev
contributed worker process cleanup fixes and automated
worker limits tests. See report.pdf for development
and contribution details.

**Repository:** https://github.com/aziz-kakhramonov/OS-Job-Runner-Team1

Earlier development tests used T0.

## Component ownership

| Component | Owner |
|---|---|
| Protocol and client | Azizbek Qahramonov |
| Scheduler and policy | Azizbek Qahramonov |
| Worker and limits | Asilbek Yo'ldoshev |
| Durability and recovery | Azizbek Qahramonov |
| Operations and report | Azizbek Qahramonov |
| Testing and load | Azizbek Qahramonov |

Team leader: Azizbek Qahramonov.

The registered team consists of six members.
The table reflects the work delivered in this revision.

## Final verification

December 18, 2026:

- Core tests: 13/13 passed.
- Recovery assertions: 15/15 passed.
- Worker limits tests: 6/6 passed.
- Server file descriptors: 6 -> 6.
- Worker file descriptors: 4 -> 4.

## Build

Ubuntu 22.04 or 24.04 with `build-essential` is the required target. No external libraries are needed.

1. The default `TEAM ?= 1` in `Makefile` matches the registered team. Use a fresh working directory without an old T0 `jobs.log` if upgrading the development version.
2. Run `make` from the root. It produces `server`, `worker`, and `client`.
3. `make clean` removes the executables (not the journal or outputs).

## Run (three terminals)

```sh
./server 5000
./worker 127.0.0.1 5000 1
./client 127.0.0.1 5000 submit 'echo hello' 10
```

Use the returned ID in `status`, `cancel`, and `fetch`:

```sh
./client 127.0.0.1 5000 status T1-1
./client 127.0.0.1 5000 fetch T1-1
```

`T1-1` is only an example using the registered team prefix. The worker's last argument is K, the number of simultaneous jobs, default 1. Several workers may connect. The server uses one thread per connection, with a mutex around the shared job table and journal. The worker uses poll and one child process group per job. Commands run through `/bin/sh -c`.

**Safety:** this is an intentionally unauthenticated educational remote shell runner. Run only in isolated, trusted VMs or a private lab network, as an unprivileged user. Do not expose the port to the Internet or use real/sensitive data. It is not a sandbox for untrusted commands.

## Scheduling and persistence

Priority (0–9) grows by one for every five seconds spent queued, capped at 9; ties use submission order. The journal records SUBMIT and STATE events before the table is updated. Finished output is saved on the server before the terminal state is journalled. Restart replays complete records and requeues RUNNING jobs. Worker restart is manual. A lost worker connection requeues its jobs (unless cancellation was requested), so jobs may execute more than once; a disconnect cannot prove remote execution has stopped. Commands are limited to 1900 bytes to fit the journal after encoding. Output is truncated at the first 65536 bytes while the remaining output is drained.

## Tests

```sh
bash tests/test_all.sh
bash tests/test_recovery.sh
bash tests/test_worker_limits.sh
```

The script is an independent reproduction of the 13 published rows, not the instructor's private script. It uses a temporary directory and a local TCP port; do not run while other jobs or instances of the runner are active. `PORT=5500` selects another port. `LOG_DIR=/absolute/path` saves logs outside the repository. See `docs/verification.txt` for actual development results.

## Two-machine demonstration

Use two Ubuntu VMs with network access to one another, or two physical machines on a trusted network. Clone/copy the same source revision and run `make` on both. Run `ip a` on each. Start the server on VM 1 (`./server 5000`); start the worker on VM 2 (`./worker SERVER_IP 5000 1`). Run the client against SERVER_IP, not 127.0.0.1 on VM 2. Submit, status, fetch; then show recovery after SIGKILL of the server with a running job, stop the old worker with SIGTERM, restart server in the same directory, and restart worker. See `docs/defence.md`.

On 15 December 2026, all 13 independent tests passed on the Ubuntu host with TEAM_NUMBER=1. Two Ubuntu 24.04 LTS VMs were used: os-server (192.168.122.216) and os-worker (192.168.122.98). The client ran on the host. Remote execution, timeout, cancellation, recovered jobs T1-4/T1-5 and new ID T1-6 were verified. The journal shows T1-4 changing from RUNNING to QUEUED and then DONE. Re-fetch of the pre-crash output T1-1 and immediate post-restart statuses were not captured in the supplied transcript. Do not commit `jobs.log`, `out/`, or executables.


### Final distributed verification (18 December 2026)

- Server VM: 192.168.122.216.
- Worker VM: 192.168.122.98.
- Worker concurrency: K=2.
- T1-1 retained its output after server restart.
- T1-2 and T1-3 recovered from RUNNING to QUEUED.
- T1-4 remained QUEUED.
- All three recovered jobs completed successfully.
- New job T1-5 completed successfully.
