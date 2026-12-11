# ONNX Runtime 1.32.0 for QNX SDP 8.0 (feature P1-17, "On-target vision"): feasibility, unfinished

Status, 2026-12-10. This is a feasibility attempt, stopped part-way on request. It is **not** a
working port. Nothing here ran on QNX, and no number in this file is a QNX timing.

| Stage | Result |
| --- | --- |
| 1. What ONNX Runtime needs | Found (see "What it needs") |
| 2. Fetch, within the 100 MB limit | Done. 65.6 MB in all: 27.1 MB of git objects for a sparse clone of tag `v1.32.0`, and 12 archives of 38.5 MB (the largest, ONNX, is 8.1 MB) |
| 3. Configure for x86_64 | Done (CMake 4.5.1, qcc 12.2, libc++) |
| 4. Configure for aarch64le | Started, stopped before it finished. Not known to work |
| 5. Build for x86_64 | Stopped at about 60% in the first run and 43% in the second (the second run rebuilt after a flag change). `libonnxruntime.so` does **not** exist. 467 object files and 87 static libraries were built before the stop (abseil, protobuf, re2, flatbuffers, ONNX, MLAS and most of the framework) |
| 6. Build for aarch64le | Not started |
| 7. Run `ortcheck` on QNX | Not done. The program is written and compiles for both targets with `-Wall -Wextra -Werror` against the real header; it was never linked or run |

## What it needs

| Need | Detail |
| --- | --- |
| Build host | Linux or WSL2. CMake 3.26 or newer (4.5.1 used, the MuJoCo port's copy), `make`, `patch`, Python 3.10 or newer. No `unzip` is needed (CMake reads the zip files) |
| Toolchain | `ports/onnx/qnx-toolchain.cmake`, which includes the MuJoCo port's file (qcc and q++, the `-V` variants, `-D_QNX_SOURCE`). C++20 with libc++ was used |
| Host protoc | A Linux x86_64 `protoc` (33.6, 3.4 MB, from ORT's own dependency list), because the build runs it while cross-compiling |
| Dependencies | 12 archives named in ORT's `cmake/deps.txt`: abseil, re2, protobuf, protoc, date, mp11, json, GSL, safeint, flatbuffers, onnx, eigen. `build.sh` downloads exactly those, checks each SHA-1 against `deps.txt`, and hands them to ORT's own mirror setting (`onnxruntime_CMAKE_DEPS_MIRROR_DIR`), so CMake makes no network request |
| Not needed (switched off) | cpuinfo (it has no QNX back end), KleidiAI, XNNPACK, mimalloc, telemetry, Python, tests, training, contrib ops, ML ops, device discovery |
| ORT's own QNX support | None found: the words "QNX" do not appear in ORT 1.32.0's `CMakeLists.txt`, `build.py`, `onnxruntime.cmake` or `onnxruntime_external_deps.cmake` |

## What did not build, and what was changed

Found by compiling. Every change is a patch in `patches/` (git format, applied once by `build.sh`)
or a flag in `build.sh`.

| Problem on QNX 8.0 (checked against the installed headers) | Where | Change |
| --- | --- | --- |
| `pthread_setaffinity_np`, `cpu_set_t`, `SYS_gettid`, `sched_getcpu`, `getauxval` do not exist | `platform/posix/env.cc`, `common/threadpool.cc`, `common/logging/logging.cc` | Patch 0001: no thread affinity on QNX, profiler core number is 0, thread id from `pthread_self()` |
| No `<sys/syscall.h>`; `SYS_getpid` does not exist | `env.cc`, `logging.cc` | Patch 0002: guard the include, use `getpid()` |
| `struct dirent` has no `d_type`, no `DT_*` | `platform/path_lib.h` | Patch 0002: use the `stat()` based directory walk ORT already has for AIX |
| GCC 12.2 with libc++ and `avx512fintrin.h` give false `array-bounds`, `alloc-size-larger-than`, `maybe-uninitialized` errors, because ORT sets `COMPILE_WARNING_AS_ERROR` on every target | every ORT target | `cmake --compile-no-warning-as-error` in `build.sh`. Warnings stay on |
| ORT's own work-around for the GCC 12 warning tests the compiler id `GNU`; qcc reports `QCC` | `cmake/CMakeLists.txt` | Not patched; the flag above covers it |

After the patches `logging.cc` and `threadpool.cc` compiled. **Not yet compiled after the patch:**
`path_lib.cc` and `env.cc` (the run was stopped before they were reached). Treat those two fixes
as untested.

## Known gaps, if the build is finished

- `core/common/cpuid_info.cc` has no QNX aarch64 branch: CPU features (dot product, i8mm, SVE) would
  read as absent, so ORT would use baseline NEON. This is from reading the source; it was not run.
- Thread pinning does not work (patch 0001). QNX would need `ThreadCtl(_NTO_TCTL_RUNMASK, ...)`.
- `GetCanonicalPath` in `env.cc` returns "not implemented" on QNX (it knows only `F_GETPATH`, Linux
  `/proc` and FreeBSD). Whether a model loads from a file without it is for `ortcheck` to show.
- The library and `flatc` (built for the target, never run) add build time. The size of
  `libonnxruntime.so` is unknown.
- No detector model was chosen or fetched. `docs/datasets.md` 5.7 names "a nano-size detector
  exported to ONNX"; that is a separate download and a separate licence check.

## Files

| File | What |
| --- | --- |
| `build.sh` | `ports/onnx/build.sh [x86_64\|aarch64le] [fetch\|configure\|build\|stage\|all]`. Fetches, patches, configures, builds `libonnxruntime.so`, stages it and builds `ortcheck`. Everything lands under `$HOME/ports-onnx`, outside the repository. Stops at 100 MB of downloads (`WFS_DL_LIMIT_MB`) |
| `qnx-toolchain.cmake` | The MuJoCo port's toolchain file, included |
| `patches/0001`, `0002` | The only changes to ORT source (above) |
| `test/make_model.py` | Writes a two-node ONNX model (Y = Relu(A + B), float [1,4]) with the Python standard library only |
| `test/ortcheck.c` | C11 program using the ORT C API: loads that model, checks the four output values exactly, times 200 runs. Run it as `ortcheck add_relu.onnx` |
| `tests/py/test_onnx_port.py` | Host tests of the model writer (decoded again with a small protobuf reader) and of the shape of `build.sh` |

## Decision it touches

`docs/decisions.md` D-21 keeps the QNX side free of third-party libraries for P0 and says to revisit
it for ONNX Runtime. Nothing in `qnx/` links ONNX Runtime; the C API in `ortcheck.c` shows a C11
caller can use it, so `wfs-eyes` would not need C++. Whether to adopt it is for the user: the cost
measured so far is a 65.6 MB download, a handful of source-level QNX gaps (listed above), and a
build that has not finished.
