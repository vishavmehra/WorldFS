# Makefile -- WorldFS top level.
#
# Part 1 (host): unit and contract tests with the host C compiler. Works on Windows (MSYS2
#   gcc, run as mingw32-make) and on Linux. Use this one every day.
# Part 2 (QNX): builds with qcc from QNX SDP 8.0 (needs the SDP; `make help` lists the targets).
#   Built with qcc 12.2 for x86_64 and aarch64le with no errors and no warnings, 2026-12-10. What is
#   still to be checked on a running target is marked VERIFY below.
# Paths here are relative on purpose: the repository path may contain a space.

.DEFAULT_GOAL := all

help:
	@echo "WorldFS make targets. On Windows with MSYS2 the command is mingw32-make."
	@echo ""
	@echo "Host side (no QNX, no key):"
	@echo "  make models        fetch the arm model once (about 35 MB, pinned to one commit)"
	@echo "  make host-test     C unit and contract tests; the last line says how many passed and failed"
	@echo "                     NPROC=2 compiles two at a time (default 4)"
	@echo "  make py-test       Python tests (needs the .venv of README.md)"
	@echo "  make start-host    simulated arm, camera frames, coprocessor in replay mode, dashboard"
	@echo "                     at http://127.0.0.1:8765; stop with Ctrl+C or: sh tools/start_host.sh stop"
	@echo "  make check-clone   repeat README.md's host steps from a fresh clone (needs the network)"
	@echo ""
	@echo "QNX (needs QNX SDP 8.0 and QEMU; Linux or WSL2 Ubuntu):"
	@echo "  make qnx-check     is the SDP, qcc, mkqnximage, QEMU there? (read only)"
	@echo "  make               build the QNX programs and helpers (ARCH is x86_64 by default)"
	@echo "  make image         build them and the bootable QEMU image"
	@echo "  make run           boot the image on this terminal; leave QEMU with ctrl-a x"
	@echo "  make start         make image, then make run (start make start-host first, in another terminal)"
	@echo "  make test          the full test plan on the target"
	@echo ""
	@echo "Steps in order: README.md, sections 'Run on a laptop' and 'Run it on QNX'."

# ============================ Part 1: host ============================

ifeq ($(OS),Windows_NT)
EXE     := .exe
VENV_PY := .venv/Scripts/python.exe
else
EXE     :=
VENV_PY := .venv/bin/python
endif

HOST_CC      ?= gcc
HOST_CFLAGS  := -std=c11 -Wall -Wextra -Werror -O2 -g -Iqnx/common -Itests/unit
HOST_LDLIBS  := -lm -pthread
BUILD_HOST   := build/host
PYTHON       ?= $(VENV_PY)

# Every tests/unit/test_*.c and tests/contracts/c_*.c is one program.
# A test names the qnx sources it links in one line:   // SOURCES: qnx/plan/kin.c qnx/x/y.c
TEST_SRCS := $(wildcard tests/unit/test_*.c) $(wildcard tests/contracts/c_*.c)
TEST_BINS := $(foreach s,$(TEST_SRCS),$(BUILD_HOST)/$(basename $(notdir $(s)))$(EXE))
HEADERS   := $(wildcard qnx/*/*.h qnx/*/*/*.h)

sources_of = $(shell sed -n 's|^// SOURCES:||p' $(1) | tr -d '\r')
find_test  = $(firstword $(wildcard tests/unit/$(1).c tests/contracts/$(1).c))

.SECONDEXPANSION:
$(BUILD_HOST)/%$(EXE): $$(call find_test,$$*) $$(call sources_of,$$(call find_test,$$*)) \
                       $(wildcard tests/unit/*.h) $(HEADERS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $(filter %.c,$^) $(HOST_LDLIBS)

# The test programs build in parallel (NPROC jobs, default 4; NPROC=1 is the old serial build).
# A sub-make compiles them, so the run below keeps its order and its single last line.
# -Otarget keeps one compile error together; it needs make 4, so older makes go without it.
NPROC ?= 4
OSYNC := $(if $(filter output-sync,$(.FEATURES)),-Otarget)
host-build: $(TEST_BINS)
	@:

# Build, then run every host test, then the shell contract tests and the include check.
# The loop globs the same files as TEST_SRCS instead of expanding TEST_BINS: with 228 programs the
# expanded command passed 8191 characters and Windows cut the shell script short.
# One summary line, always last; non-zero exit if anything failed.
host-test:
	@$(MAKE) --no-print-directory -j$(NPROC) $(OSYNC) host-build
	@p=0; f=0; \
	for s in tests/unit/test_*.c tests/contracts/c_*.c; do \
	    t=$(BUILD_HOST)/$${s##*/}; t=$${t%.c}$(EXE); \
	    if ./$$t; then p=$$((p+1)); else f=$$((f+1)); echo "FAILED: $$t"; fi; \
	done; \
	for t in $(wildcard tests/contracts/c_*.sh); do \
	    if sh $$t; then p=$$((p+1)); else f=$$((f+1)); echo "FAILED: $$t"; fi; \
	done; \
	if sh tools/check_includes.sh; then p=$$((p+1)); \
	else f=$$((f+1)); echo "FAILED: tools/check_includes.sh"; fi; \
	echo "host-test: $$p passed, $$f failed"; \
	[ $$f -eq 0 ]

# CLAUDE.md calls it test-host.
test-host: host-test

# Planner benchmark (lane L2; host only, NOT part of host-test): 600 seeded pick-and-place
# requests in the warehouse layout. The report is also written to results/host/bench_plan.txt.
$(BUILD_HOST)/bench_plan$(EXE): tests/bench/bench_plan.c tests/bench/bench_scene.gen.h \
        tests/bench/bench_world.h \
        $(call sources_of,tests/bench/bench_plan.c) tests/unit/ut.h $(HEADERS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $(filter %.c,$^) $(HOST_LDLIBS)

.PHONY: bench-plan
bench-plan: $(BUILD_HOST)/bench_plan$(EXE)
	@mkdir -p results/host
	@./$< > results/host/bench_plan.txt; rc=$$?; cat results/host/bench_plan.txt; exit $$rc

py-test:
	@if [ ! -f "$(PYTHON)" ] && ! command -v "$(PYTHON)" >/dev/null 2>&1; then \
	    echo "py-test: NOT RUN: $(PYTHON) missing (lane L7 creates .venv)"; exit 1; \
	fi; \
	"$(PYTHON)" -m pytest -q tests/py

# The realtime tests time the host's own scheduling (the gap between state replies, the reply rate,
# the pacing of the folder frame source), so they fail when other jobs take the CPU: 3 of 10 plant
# runs on a laptop that other jobs kept at 100% (BUG-024); 5 of 10 folder-rate runs with 16 busy
# processes on 16 logical CPUs. py-test still runs these files too; no check is removed. Run this
# target alone, with nothing else running, when a red result from it must be told apart from a
# busy host.
py-test-realtime:
	@if [ ! -f "$(PYTHON)" ] && ! command -v "$(PYTHON)" >/dev/null 2>&1; then \
	    echo "py-test-realtime: NOT RUN: $(PYTHON) missing"; exit 1; \
	fi; \
	"$(PYTHON)" -m pytest -q tests/py/test_plant_realtime.py tests/py/test_camera_realtime.py

clean:
	rm -rf build

# Host benchmark of referee_judge() over the 200-entry move set (tests/bench/bench_referee.c).
# Not part of host-test: it is slow and its numbers are timings, not pass or fail. Host numbers
# only, never QNX numbers.
BENCH_REFEREE := $(BUILD_HOST)/bench_referee$(EXE)
BENCH_DEPS    := tests/bench/bench_referee.c tests/unit/test_moveset_referee.c \
                 tests/unit/moveset_front.h tests/unit/moves_cases.gen.h tests/unit/ut.h

bench-referee: $(BENCH_REFEREE)
	./$(BENCH_REFEREE)

$(BENCH_REFEREE): $(BENCH_DEPS) $(call sources_of,tests/bench/bench_referee.c) $(HEADERS)
	@mkdir -p $(dir $@)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ tests/bench/bench_referee.c \
	    $(call sources_of,tests/bench/bench_referee.c) $(HOST_LDLIBS)

# ============================ Part 2: QNX (needs the SDP) ============================

QCC      ?= qcc
# VERIFY IN QNX 8.0: target name (x86_64 for QEMU; aarch64le for a Raspberry Pi 5)
QTARGET  ?= gcc_ntox86_64
# _QNX_SOURCE: -std=c11 alone hides the POSIX and QNX declarations the glue needs (open, clock_gettime,
# CLOCK_MONOTONIC, SIGEV_PULSE_INIT, ...); sys/platform.h lines 176-293 show which macros enable what.
CFLAGS   := -V$(QTARGET) -std=c11 -D_QNX_SOURCE -Wall -Wextra -Werror -O2 -g -Iqnx/common
# The x86_64 build is the QEMU image on the laptop: it gets config.h's QEMU-only limits. The
# aarch64le build is the hardware path and keeps the design values.
ifeq ($(QTARGET),gcc_ntox86_64)
CFLAGS   += -DWFS_QEMU_LIMITS
endif
# VERIFY IN QNX 8.0: the resource-manager and message libraries to add beyond libm
LDLIBS   := -lm

PROCS := tree referee plan ctrl armdrv safety scene eyes ask
BINS  := $(addprefix build/wfs-,$(PROCS)) build/wfs-supervisor build/wfs build/wfs-rules-lint build/wfs-audit build/wfs-lint

# Pure files of another process's folder that a process links (the rule below takes only its own
# folder and qnx/common). kin.c is the arm model: wfs-ctrl (gravity term) and wfs-safety
# (workspace check) use it.
EXTRA_ctrl    := qnx/plan/kin.c
EXTRA_safety  := qnx/plan/kin.c
# libsocket holds socket(), connect(), send(), recv(), bind(), getsockopt() and inet_pton() on
# QNX 8.0 (target/qnx/<arch>/lib/libsocket.so). libslog2 holds slog2_register() and slog2f()
# (qnx/safety/rtlog.h; the SDK help page says "Use the -l slog2 option to qcc").
LIBS_armdrv   := -lsocket
LIBS_ctrl     := -lslog2
LIBS_safety   := -lslog2

# Pure files of another process's folder that a process links (the rule below takes only its own
# folder and qnx/common). sanitize.c and color.c are the label and colour tables, jpeg.c and
# jpeg_huff.c the picture reader of .image.jpg, timing.c the lateness ring reader of .wfs/timing,
# why.c the sentences of content.md 4.2.
EXTRA_tree    := qnx/eyes/sanitize.c qnx/eyes/color.c qnx/eyes/jpeg.c qnx/eyes/jpeg_huff.c qnx/ctrl/timing.c qnx/referee/why.c \
                 qnx/whatif/whatif.c qnx/whatif/whatif_move.c qnx/whatif/past.c qnx/whatif/commit.c \
                 qnx/whatif/commit_plan.c qnx/whatif/commit_text.c qnx/imagine/imagine.c \
                 qnx/referee/checks.c qnx/referee/placement.c qnx/referee/stability.c qnx/referee/rules.c \
                 qnx/referee/rules_match.c qnx/referee/payload.c qnx/referee/rules_form.c \
                 qnx/referee/upright.c qnx/referee/inputs.c \
                 qnx/plan/kin.c qnx/plan/ik.c qnx/plan/segments.c qnx/plan/grasp.c qnx/plan/collide.c \
                 qnx/plan/path.c qnx/plan/rrt.c qnx/plan/traj.c
# P1-6, P1-7: the door and switch link (qnx/tree/actuate_link.c) reads and checks the actuator
# table with qnx/referee/actuate_table.c.
EXTRA_tree    += qnx/referee/actuate_table.c
# /whatif and /past (commit_plan runs the planner), the imagination request in queue.c (UDP), and
# the door and switch socket (qnx/tree/actuate_sock.c) need libsocket.
LIBS_tree     := -lsocket

# Pure files of another process's folder that a process links (the rule below takes only its own
# folder and qnx/common). kin.c is the arm model, sanitize.c the label and name rules; io.c,
# sockline.c and coproc_client.c are the bounded socket helpers that wfs-ask shares with wfs-eyes.
EXTRA_scene   := qnx/plan/kin.c qnx/eyes/sanitize.c
EXTRA_eyes    := qnx/plan/kin.c
EXTRA_ask     := qnx/eyes/io.c qnx/eyes/sockline.c qnx/eyes/coproc_client.c
# libsocket holds socket(), connect(), send(), recv(), bind(), getsockopt() and inet_pton() on
# QNX 8.0 (target/qnx/<arch>/lib/libsocket.so).
LIBS_eyes     := -lsocket
LIBS_ask      := -lsocket

# The QNX programs need the SDP's compiler. Say so before any qcc line runs: without this a machine
# with no SDP prints "CreateProcess ... failed (e=2)" or "qcc: not found", which tells a judge nothing.
check-sdp:
	@command -v $(QCC) >/dev/null 2>&1 || { \
	    echo "make: '$(QCC)', the compiler of QNX SDP 8.0, is not on PATH, so the QNX programs cannot be built here."; \
	    echo "make: install the SDP (free non-commercial licence), then run: source ~/qnx800/qnxsdp-env.sh"; \
	    echo "make: this machine can still run the host side without it: make host-test, make start-host."; \
	    echo "make: every target is listed by: make help"; \
	    exit 1; }

all: check-sdp $(BINS)

# Pure files of another process's folder that a process links (the rule below takes only its own
# folder and qnx/common). kin.c is the arm model and ik.c the inverse kinematics; why.c holds the
# refusal sentences, which wfs-plan also needs for a failed reach or path.
EXTRA_referee := qnx/plan/kin.c qnx/plan/ik.c
EXTRA_plan    := qnx/referee/why.c

# One rule per process: its own folder plus qnx/common.
define PROC_RULE
build/wfs-$(1): $$(wildcard qnx/$(1)/*.c) $$(EXTRA_$(1)) $$(wildcard qnx/common/*.c) $$(wildcard qnx/*/*.h)
	@mkdir -p build
	$$(QCC) $$(CFLAGS) -o $$@ $$(filter %.c,$$^) $$(LDLIBS) $$(LIBS_$(1))
endef
$(foreach p,$(PROCS),$(eval $(call PROC_RULE,$(p))))

# The supervisor lives in qnx/supervisor and installs as wfs-supervisor.
build/wfs-supervisor: $(wildcard qnx/supervisor/*.c) $(wildcard qnx/common/*.c) $(wildcard qnx/*/*.h)
	@mkdir -p build
	$(QCC) $(CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

# The helper script is copied as is.
build/wfs: $(wildcard qnx/tools/wfs)
	@mkdir -p build
	cp qnx/tools/wfs $@

# The two checkers behind `wfs lint rules` (P1-22) and `wfs audit verify` (P1-23). qnx/tools/wfs hands
# over to wfs-lint (a script, which runs wfs-rules-lint) and wfs-audit by name, so all of them go in
# the image's /system/bin (tools/mkimage.sh copies build/wfs-*). The C files make no QNX call.
build/wfs-rules-lint: qnx/tools/wfs_rules_lint.c qnx/referee/rules.c qnx/referee/rules_match.c \
                      qnx/referee/rules_form.c qnx/referee/rules_lint.c $(wildcard qnx/*/*.h)
	@mkdir -p build
	$(QCC) $(CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

build/wfs-audit: qnx/tools/wfs_audit_verify.c qnx/tree/audit_chain.c qnx/tree/sha256.c $(wildcard qnx/*/*.h)
	@mkdir -p build
	$(QCC) $(CFLAGS) -o $@ $(filter %.c,$^) $(LDLIBS)

build/wfs-lint: qnx/tools/wfs-lint
	@mkdir -p build
	cp qnx/tools/wfs-lint $@

# QEMU image (run inside WSL2 or Linux with the SDP env sourced: . ~/qnx800/qnxsdp-env.sh).
# mkimage.sh builds the binaries itself for the chosen ARCH (x86_64 or aarch64le), because the
# build/ directory holds one architecture at a time. STRICT=1 fails when a wfs-* binary is missing.
ARCH ?= x86_64
image:
	sh tools/mkimage.sh --arch $(ARCH) $(if $(STRICT),--require-all)

# Boot the image on this terminal; leave QEMU with ctrl-a x. The guest talks to the simulated arm,
# which runs on the host: start it first in another terminal with `make start-host`.
run:
	@echo "make run: the guest needs the simulated arm; if it is not running, start it in another terminal: make start-host"
	sh tools/run_all.sh --arch $(ARCH)

# Build the image, then boot it. The simulated arm is a separate program: make start-host.
start: image run

.PHONY: run check-sdp help

test: all
	sh tools/check_includes.sh
	sh tools/run_tests.sh

versions:
	@mkdir -p results
	PYTHON="$(PYTHON)" sh tools/versions.sh | tee results/versions.txt

# Host-side assets. `models` fetches the arm model only if it is missing (no key needed).
models:
	sh tools/fetch_models.sh

# Scene set for the vision tests (testing.md 6). Needs the host Python.
scenes:
	@if [ ! -f tests/gen_scenes.py ]; then echo "scenes: NOT RUN: tests/gen_scenes.py missing"; exit 1; fi
	"$(PYTHON)" tests/gen_scenes.py --seed 20261208

.PHONY: all image start test versions host-build host-test test-host py-test py-test-realtime clean
.PHONY: models scenes bench-referee

# Host-mode results: unit.txt, py.txt and summary.md in results/host (see tools/run_tests.sh --host).
results-host:
	PYTHON="$(PYTHON)" sh tools/run_tests.sh --host --out results/host

.PHONY: results-host

# Host-side walkthrough (coprocessor, dashboard, plant on loopback). Stop with: sh tools/start_host.sh stop
start-host:
	PYTHON="$(PYTHON)" sh tools/start_host.sh start

.PHONY: start-host

# Lists CONFIG-REQUEST defines and flags conflicts. DIRS="dir1 dir2" scans several trees; paths
# with a space do not work through DIRS: run sh tools/config_requests.sh "dir with space" directly.
DIRS ?= .
config-requests:
	sh tools/config_requests.sh $(DIRS)

.PHONY: config-requests

# QNX bring-up check: SDP, qcc, mkqnximage, qemu, KVM under WSL, WSL distros. Read-only.
qnx-check:
	sh tools/qnx_check.sh

.PHONY: qnx-check

# WSL2 Ubuntu-24.04: QEMU and KVM checks (read-only; prints the commands for you to run).
wsl-check:
	sh tools/setup_wsl.sh

.PHONY: wsl-check

# What a judge does on a fresh machine: clone main, make models, test-host, py-test, start-host
# smoke. Writes results/host/clean_clone.txt and deletes the clone. Needs the network.
check-clone:
	sh tools/clean_clone_check.sh

.PHONY: check-clone
# Cloud mirror tests (host/cloud, Node >= 20 built-ins only, no network).
cloud-test:
	node --test "tests/cloud/*.test.mjs"

# Rehearsal against the LOCAL Firestore emulator only: the real cloud/firestore.rules, the mirror and
# viewers.mjs. Needs Java 21+ (set WFS_EMU_JAVA) and the emulator jar firebase-tools cached. Not part of
# cloud-test, so that stays hermetic. Every request goes to 127.0.0.1.
cloud-emu-test:
	node --test "tests/cloud/emu/emulator.test.mjs"

# The hosted page in headless Chrome against the local Firestore and Auth emulators. Also needs firebase-tools
# (Auth emulator), Chrome, and network access to gstatic.com and apis.google.com (the SDK loads from there), so it
# is slow or flaky on a poor connection (flaky-network: do not treat a cold-run timeout as a code failure).
# WFS_EMU_SERVICES=<json {fs, auth}> reuses emulators already running.
cloud-page-test:
	node --test --test-timeout=900000 "tests/cloud/emu/page.test.mjs"

.PHONY: cloud-test cloud-emu-test cloud-page-test
