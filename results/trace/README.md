# Kernel trace of a `mv`, measured in QEMU on the laptop

**Every number on this page was read from a QNX kernel trace taken in QEMU on the laptop, KVM on.** Tracing slows the system, and the laptop's CPU stalls (see `results/timing/README.md`) show up in it. Nothing here is a timing guarantee, a deadline measurement or a certification claim.

## What was traced, and what was not

* **Traced:** a `mv` that `wfs-tree` **refuses**: `mv /world/by-class /world/lost+found/`. It exited with status 1, `mv: bad '/world/by-class': Read-only file system`, and `/world/.wfs/why` answered `Views are read-only. The objects they list are moved by their own path.` (`raw/trace_mv_out.txt`, `raw/wfs_why.txt`, `raw/mv_choice.txt`).
* **Not traced:** the shelf-to-tote move `mv /world/shelf/gear /world/orders/1042/`. In this guest nothing puts objects into `/world` (no plant, no camera), so `/world/shelf/gear` does not exist. The working move in QEMU is lane L38's; **awaiting L38 run**. Until then no trace here shows a move that succeeds, the referee approving, the planner, the controller or the arm. The refused `mv` is stated as refused everywhere in this folder; it is not a move.
* What the trace does show: the real `mv` command reaching `wfs-tree` as a message, the resource manager answering, and the three high-priority processes (`wfs-ctrl`, `wfs-safety`, `wfs-armdrv`) running their message traffic in the same window.

## How it was taken

`tools/evidence/run_trace.sh` boots the evidence image (`procnto-smp-instr`, built by `tools/evidence/build_image.sh`), types `tools/evidence/guest/ev_trace.sh` into the console, which starts eight of the nine processes with `wfs-start` (`armdrv safety ctrl scene eyes referee plan tree`; `wfs-ask` is optional and was not started; `wfs-armdrv --loopback`, no plant), runs `tools/trace_mv.sh` (it starts `tracelogger -c -s 60 -F1 -F2`, runs the `mv`, stops the logger), uploads the files, then on the host runs `traceprinter` and `tools/trace_summary.py`. Guest console transcript: `raw/console.txt`.

## What the trace says

Window = from the `mv` process's creation to its exit, **30.226 ms** (`summary.txt`):

| Process | Runs in the window | CPU time | First run | Last run |
| --- | --- | --- | --- | --- |
| `mv` | 136 | 3.310 ms | 0.616 ms | 29.997 ms |
| `wfs-safety` | 53 | 0.772 ms | 0.823 ms | 29.978 ms |
| `wfs-armdrv` | 42 | 0.490 ms | 0.837 ms | 29.970 ms |
| `wfs-ctrl` | 22 | 0.308 ms | 4.458 ms | 29.175 ms |
| `wfs-tree` | 34 | 0.666 ms | 19.596 ms | 20.646 ms |

* `mv` sent **4 messages to `wfs-tree`**, the first at 19.595 ms into the window; `wfs-tree` ran 34 times for 0.666 ms of CPU inside a 1.05 ms span, sending 15 messages to `proc_pool_thread` and 10 to `fsys_resmgr`, and the `mv` ran on to its exit about 9 ms after `wfs-tree`'s last run.
* No `wfs-referee`, `wfs-plan` or `wfs-scene` run appears in the window (`summary_window_all_processes.txt` lists every process that ran): this `mv` is refused in `wfs-tree` itself, because the path is a view.
* In the same 30 ms `wfs-safety` sent 25 messages and `wfs-ctrl` 14 to `wfs-armdrv`.
* Whole trace, 4.042 s, 226,830 events, 2 CPUs (`summary_whole_trace.txt`, `event_counts.txt`): `wfs-ctrl` sent 6,102 and `wfs-safety` 3,866 messages to `wfs-armdrv`; `wfs-eyes` ran 10 times. Those are message counts, not loop ticks; for what the 1 kHz loop actually received see `results/timing/README.md`.

What this trace does **not** show: the loop pre-empting perception (perception was idle: `wfs-eyes` ran 10 times in 4 s, no camera), priority inheritance across a message (E-13: no urgent request was made in the window), a deferred reply (a refused `mv` is answered at once, so the reply is not parked).

## Files

| File | What it holds |
| --- | --- |
| `summary.txt` | `tools/trace_summary.py` on the mv window: processes, bursts, messages |
| `summary_window_all_processes.txt` | the same window with every process shown, not only `wfs-*` and `mv` |
| `summary_whole_trace.txt` | the whole 4.04 s, `wfs-*` processes only |
| `event_counts.txt` | the 12 most frequent kernel event types of the whole trace |
| `wfs_mv_window.txt` | the traceprinter text of the mv window only (3,035 event lines) with the full trace header |
| `wfs_mv.kev.gz.part-aa`, `-ab` | the whole raw trace (3.9 MB), gzip-compressed and cut in two because the commit hook refuses files over 1 MB: `cat wfs_mv.kev.gz.part-* \| gunzip > wfs_mv.kev` |
| `raw/` | what the guest sent unchanged (console transcript, `mv` output, status, timing, `pidin`, versions) and the host record. `wfs_events.txt` and `wfs_mv.log` are empty: nothing was logged |

Regenerate the full text and the summaries from the `.kev` (SDP 8.0's `traceprinter`, version 1.02):

```sh
cat wfs_mv.kev.gz.part-* | gunzip > wfs_mv.kev
traceprinter -f wfs_mv.kev -o wfs_mv.txt
sed 's/^ *TRACE_/TRACE_/' wfs_mv.txt | python3 tools/trace_summary.py -
```

## Things found on the way

* `tools/trace_summary.py` fails with `no TRACE_CYCLES_PER_SEC in the header` on `traceprinter` 1.02 text, because that version pads the header names with leading spaces. The `sed` above removes them; `tools/evidence/run_trace.sh` does it. `tools/trace_summary.py` was not edited (not this lane's file); the fix is to accept leading spaces in its `HEADER` pattern.
* `tools/evidence/run_trace.sh` is slow when it writes to a Windows drive from WSL: the 18 MB traceprinter text took about 20 minutes to read back under host load. Run it with `--out` on the Linux filesystem and copy the results.
* The guest has no `/dev/shmem` directories (`mkdir /dev/shmem/x` fails with `Function not implemented`), so the guest script writes to `/tmp/evt`.

## Conditions

| Item | Value |
| --- | --- |
| Where | QEMU emulator version 8.2.2 on a laptop (Intel Core i7-10875H), inside WSL2 on Windows 11, `--enable-kvm --cpu host -smp 2 -m 1G` (`raw/qemu_cmdline.txt`) |
| Kernel | `procnto-smp-instr` of QNX SDP 8.0, `TRACE_KERNEL_VERSION 2.8.0`, 2,514,644,382 cycles per second as the guest reports it |
| Source measured | `qnx/` unchanged from e9d6440, the base of lane/L43; image built by `tools/evidence/build_image.sh` |
| Measured | 2026-12-10, trace taken 16:41 UTC (`raw/host_env.txt`) |
| Host load | WSL load average 2.97 before, 4.22 after (`raw/host_env.txt`); other lanes' builds and QEMUs ran on the same machine |
| Runs | one |
