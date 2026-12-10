# MuJoCo 4.1.0 for QNX SDP 8.0 (feature P1-18, "Plant on QNX")

Status, 2026-12-09/10, measured on this laptop and in a QEMU guest. Nothing here is certified,
and no timing in this file is a QNX timing claim.

| Stage | Result |
| --- | --- |
| 1. Source | Done. MuJoCo tag 4.1.0, the same version the host pins (`mujoco==4.1.0`, `host/requirements.txt`) |
| 2. Core library for QNX x86_64 | Done. `libmujoco.so.4.1.0`, 0 build errors, 3 small patches (below) |
| 3. Headless test program, run in the QNX QEMU guest, compared with the host | Done. 14 step counts compared; arm joints agree to 5.6e-15 after 5000 steps; resting objects differ by up to 3.3e-6 in position and 4.2e-4 in velocity (see Results) |
| 4. aarch64le | Built, 0 errors, **and run** in a QNX 8.0 aarch64le QEMU guest (full emulation, no KVM) from a RAM-only boot image, because this SDP has no disk driver for that target. 5 step counts (1 to 1000); against the host the differences are the same size as x86_64's, and against the x86_64 guest they are at most 2.0e-14 (`qpos`) and 7.2e-13 (`qvel`) (see Results, "aarch64le") |
| 5. Plant prototype `wfs-plant` (`plant/plant.c`) | Built for both targets (0 errors, `-Wall -Wextra -Werror`). **Run** in the x86_64 guest: 1000 lock-step ticks over UDP from the host's own client code, state replies match the host plant to 3.6e-15 (`q`), 4.3e-14 (`qd`), 1.3e-11 (`tau`) (see "The plant prototype"). Lock-step only: no wall-clock mode, no frame link. Built for aarch64le, **not run** there |

What this is **not**: it is not wired to `wfs-armdrv` or `/dev/arm0`, it ran in the stock QNX 8.0 QEMU
image (x86_64) or a RAM-only image (aarch64le), not in an image holding the `wfs-*` processes, and
it sends no camera frames. "Plant fully on target" (the second half of P1-18) is a prototype, not
finished. See "What remains".

The code here is C++ third-party code, kept outside `qnx/`. `qnx/` stays C11 with no external
library (CLAUDE.md sections 3 and 5.6). The C files here, `test/mjtest.c` and `plant/plant.c`, are
ours: C11, they include `qnx/common/config.h` and `ipc.h` read-only for the record layouts, and
they link `libmujoco.so`, which is why they live here and not under `qnx/`.

## Files

| File | What |
| --- | --- |
| `build.sh` | Fetches, patches and builds the core library plus `mjtest` and `wfs-plant`, for `x86_64` or `aarch64le`. Everything lands under `$HOME/ports`, outside the repository |
| `qnx-toolchain.cmake` | CMake toolchain file for qcc. The SDP has none for CMake, so this is written here (CMake 4.5.1 already knows QNX; the file only names the compilers and variants) |
| `patches/0001..0003` | The only changes to MuJoCo source. `git apply` format |
| `test/mjtest.c` | Loads a model with `mj_loadXML`, steps N times, prints every `qpos` and `qvel` with `%.17g` |
| `mjref.py` | The same run on the host with the Python `mujoco` package, and a row-by-row comparison |
| `make_bundle.sh` | Packs the arm scene and every file it loads into one tar for the guest |
| `ram_image_aarch64le.sh` | Builds a RAM-only QNX aarch64le boot image with `mkifs`, boots it in `qemu-system-aarch64` and collects `mjtest` output from the serial console. Stops only the QEMU it started |
| `plant/plant.c` | `wfs-plant`: the simulated world as one QNX process, lock-step UDP, same protocol as `host/plant/plant.py` (C11, about 400 lines) |
| `plant/plantcheck.py` | Test driver for `wfs-plant`: writes the command sequence, runs the host plant on it, drives a plant over UDP, sends malformed datagrams, compares two state files. Standard library plus `host/plant/bridges.py`; only `cmds` and `ref` need `mujoco` |
| `LICENSE.mujoco` | MuJoCo's licence (Apache-2.0), copied unchanged from the 4.1.0 tag |

## Build

```
# in WSL2 Ubuntu or Linux, with the QNX SDP 8.0 installed (default $HOME/qnx800)
ports/mujoco-qnx/build.sh x86_64        # or aarch64le
```

Environment: `QNX_SDP`, `WFS_PORTS_DIR` (default `$HOME/ports`), `WFS_JOBS` (default 2),
`WFS_CXXLIB` (`cxx` = libc++, the default; `gpp` = libstdc++, not tried). Output:
`$WFS_PORTS_DIR/out-<arch>/{lib,bin,include}`. The script pins the MuJoCo commit and refuses to build
anything else. It needs `git` and `curl`; it uses a CMake on `PATH` when that is 3.16 or newer and
otherwise fetches Kitware's 4.5.1 binary and checks its SHA-256.

Measured: a from-scratch x86_64 build (empty build directory, all seven dependencies fetched again)
took 31 minutes at `-j2` on the shared laptop, with the CMake and MuJoCo clones already on disk.

**Reproducibility, measured.** The x86_64 library and `mjtest` that were run in the QEMU guest were
rebuilt from scratch with the committed `build.sh`. The SHA-256 values are identical:

```
ec1014c0dc261bb922300763b118557deed7e5db3013ca7a1601628944adcb09  bin/mjtest
bfeaab56944dfe9dc19f608f068a987708247b4f33a0e39b2339ce43a60506d0  lib/libmujoco.so.4.1.0
```

(That holds for the same SDP, the same paths and the same day's source; it is not a promise across
machines.) `wfs-plant`, built by the same script from `plant/plant.c` (x86_64):

```
92c3bb6016e0b378653e8a32c48f13566cfffce16c8ede3a6a5da7f9cef4d763  bin/wfs-plant
```

The aarch64le build, from the same script:

```
cc3b4d431bd63f719d84737f2389c09fdd8689940fcb6208259bdc3e80a65dc5  bin/mjtest
31fb550a08f94d0b8f4710d31266e013a369ba63349fe6ea4ce249f3dcf4bb82  bin/wfs-plant
355356d5206b97108eae9acb1b7a15b7c85006e5fd1b8222a182a93a21484ff6  lib/libmujoco.so.4.1.0
```

## Downloads and sizes

Nothing is downloaded into the repository. Sizes below are on-disk sizes I measured; wire sizes
were not measured, so the total is an upper bound. All together well under the 500 MB limit.

| What | Size | Licence | Fetched by |
| --- | --- | --- | --- |
| CMake 4.5.1 Linux binary (only if no CMake 3.16+ on `PATH`) | 67 MB download, 215 MB unpacked | BSD-3-Clause | `build.sh` (SHA-256 checked) |
| MuJoCo 4.1.0, sparse clone with no blobs fetched for unused folders | 27 MB on disk (15 MB of it `.git`); the full tree is 124 MB, mostly `doc/`, `mjx/`, `test/` | Apache-2.0 | `build.sh` |
| libccd 7931e76 | 0.9 MB | BSD-3-Clause | CMake FetchContent |
| lodepng 2256188 | 1.6 MB | zlib | CMake FetchContent |
| MarchingCubeCpp f03a1b3 | 0.2 MB | public domain or MIT | CMake FetchContent |
| miniz 77d0dce | 2.5 MB | MIT | CMake FetchContent |
| qhull d1c2fc0 | 8.6 MB | Qhull licence (BSD-like, `COPYING.txt`) | CMake FetchContent |
| tinyobjloader 2945a96 | 4.2 MB | MIT | CMake FetchContent |
| tinyxml2 e6caeae | 4.5 MB | zlib | CMake FetchContent |

The seven dependencies are exactly the ones MuJoCo's own `cmake/MujocoDependencies.cmake` fetches
for the core library; MuJoCo pins each to a commit. Their licence texts ship inside the source
trees; if the library is redistributed, redistribute those notices with it. Disk use after both
builds: about 59 MB per build directory, 7 MB per output.

## Patches (all three: MuJoCo source, one concern each)

| Patch | Why | Effect on other platforms |
| --- | --- | --- |
| `0001-miniz-c99-on-qnx.patch` | miniz's CMake forces C90. The QNX 8.0 `<stdlib.h>` defines `atexit()` as `static inline` (stdlib.h:95), and `inline` is not a C90 keyword, so all four miniz sources fail with "expected ; before int". Build miniz as C99 on QNX | none (guarded by `CMAKE_SYSTEM_NAME STREQUAL "QNX"`) |
| `0002-qnx-localtime-r.patch` | `mju_localTimeStr` picks `localtime_r` by `_POSIX_C_SOURCE`, `__APPLE__`, `__linux__` and a few more, else `#error`. MuJoCo builds with strict `-std=c11`, where QNX does not define `_POSIX_C_SOURCE`. QNX has `localtime_r` (`time.h:254`), so add `__QNX__` | none |
| `0003-optional-gl-renderer.patch` | The classic OpenGL renderer (`mjr_*`) and UI (`mjui_*`) are compiled into `libmujoco`, and `src/render/classic/glad/glad.c` includes `<link.h>`, which the SDP does not have. Adds option `MUJOCO_BUILD_RENDER` (default ON); the QNX build passes OFF and links no renderer. Programs that call `mjr_*` use `src/render/noop`, which upstream already provides | none (default ON) |

I did not need patches for `dlopen` (QNX `dlfcn.h` has it in libc, no `-ldl`), threads (pthread is in
libc), or sockets (no network code in the core library, so no `-lsocket`).

## Options turned off, and the toolchain file's one flag

| Setting | Why |
| --- | --- |
| `MUJOCO_BUILD_SIMULATE`, `_STUDIO`, `_EXAMPLES`, `_TESTS`, `MUJOCO_TEST_PYTHON_UTIL` OFF | Brief: core library only. They need GLFW/OpenGL/Python or build many extra targets |
| `MUJOCO_BUILD_RENDER` OFF (patch 0003) | No GL on the target; the plant is headless |
| `MUJOCO_ENABLE_AVX`, `MUJOCO_ENABLE_AVX_INTRINSICS` OFF | Portable x86_64 baseline. Not measured with AVX on. The host wheel's setting was **not** checked (see the guess under Results) |
| `MUJOCO_ENABLE_LTO` OFF | Not tried with qcc |
| Only target `mujoco` is built | No plugins (`plugin/`), no `simulate`, no Python bindings are compiled |
| Toolchain `-D_QNX_SOURCE` | MuJoCo sets `CMAKE_C_EXTENSIONS OFF` (strict `-std=c11`). In strict mode QNX headers hide POSIX names unless a feature macro asks; `_QNX_SOURCE` is QNX's own "expose everything" macro (`sys/platform.h`) |

Compiler: qcc 12.2.0, C++ variant `gcc_ntox86_64_cxx` / `gcc_ntoaarch64le_cxx` (libc++). Both exist
in this SDP (`qcc -V`). `libmujoco.so` needs `libm.so.3`, `libc++.so.2`, `libc.so.6`,
`libgcc_s.so.1`; all four are in the stock QNX image. Build warnings, none touched: x86_64 141 and
aarch64le 87, 0 errors. They are `-Wunused-function` (76, in MuJoCo), `-Walloc-size-larger-than`
(53, from the SDP's libc++ `<new>`, x86_64 only), and `-Wstringop-overflow/overread` (libc++ string
helpers). `mjtest.c` itself builds with `-Wall -Wextra -Werror` clean.

## Test program and how it was run

`mjtest <model.xml> [steps]`: `mj_loadXML`, reset to keyframe 0, `mj_step` N times, print
`version`, `model`, `steps`, then every `qpos` and `qvel` as `%.17g`, then `wall_s`.
`mjref.py run <model.xml> [steps]` prints the same lines with the host `mujoco` 4.1.0 (the project's
Python 3.12 environment, Windows x86_64 wheel). The model is the WorldFS arm scene (the arm with
its gripper, the places and the objects on them): nq=142, nv=123, nu=8, 40 bodies, 171 geoms,
94 meshes, dt=0.001.

Guest: the stock QNX 8.0.0 x86_64 QEMU image that `tools/run_demo.sh` boots (`QNX noname 8.0.0
2026/10/30-09:10:05EDT x86pc x86_64`), 2 CPUs, 1 GB, KVM. Files reach the guest over the QEMU
user-mode network with the guest's own `curl`. The guest's `/data` disk is 128 MB and frees
deleted blocks only a few seconds after a `sync`: extract the bundle only after `sync; sleep 15`
following any `rm -rf` of the previous one, or `tar` stops with "No space left on device".

```
# host (WSL): build, pack, serve
ports/mujoco-qnx/build.sh x86_64
sh ports/mujoco-qnx/make_bundle.sh $HOME/ports/serve/bundle.tar     # WFS_MODELS_DIR if models are elsewhere
cp $HOME/ports/out-x86_64/lib/libmujoco.so.4.1.0 $HOME/ports/out-x86_64/bin/mjtest $HOME/ports/serve/
(cd $HOME/ports/serve && python3 -m http.server 8931 --bind 127.0.0.1) &

# guest console (sh tools/run_demo.sh --headless, then --console --cmd '...')
mkdir -p /data/mj/lib /data/mj/bin && cd /data/mj
curl -s -o lib/libmujoco.so.4.1.0 http://10.0.2.2:8931/libmujoco.so.4.1.0
curl -s -o bin/mjtest http://10.0.2.2:8931/mjtest && chmod +x bin/mjtest
curl -s http://10.0.2.2:8931/bundle.tar | tar -xf -
LD_LIBRARY_PATH=/data/mj/lib ./bin/mjtest data/scene.xml 1000 > guest.txt

# host: the reference and the comparison
python mjref.py run <extracted bundle>/data/scene.xml 1000 > host.txt
python mjref.py compare host.txt guest.txt
```

## Results

Same model, same keyframe, same step count, host `mujoco` 4.1.0 (Windows x86_64) against this port
(QNX 8.0 x86_64 in QEMU). Differences are absolute, over all 142 `qpos` and 123 `qvel` values.
"Identical" is the number of the 265 printed values equal to the last bit.

| Steps | Contacts | max abs diff qpos | max abs diff qvel | Identical values |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 2.2e-16 | 3.5e-18 | 237 |
| 10 | 0 | 2.2e-16 | 1.4e-17 | 238 |
| 20 | 72 | 1.4e-06 | 3.1e-04 | 124 |
| 30 | 72 | 2.7e-06 | 5.2e-04 | 122 |
| 40 | 72 | 3.1e-06 | 2.1e-04 | 121 |
| 50 | 72 | 2.6e-06 | 3.6e-04 | 118 |
| 60 | 72 | 3.1e-06 | 3.5e-04 | 117 |
| 70 | 72 | 3.1e-06 | 2.1e-04 | 117 |
| 80 | 72 | 2.4e-06 | 3.8e-04 | 118 |
| 90 | 72 | 1.8e-06 | 1.6e-04 | 118 |
| 100 | 72 | 1.3e-06 | 2.4e-04 | 118 |
| 500 | 72 | 1.9e-06 | 3.4e-04 | 121 |
| 1000 | 72 | 3.0e-06 | 2.3e-04 | 117 |
| 5000 | 72 | 3.3e-06 | 4.2e-04 | 116 |

Reading it:

* `version`, the model dimensions, the simulated time and the contact count match exactly at every
  step count.
* **Before contact (steps 1 to 10, no contacts) the two agree to rounding**: 2.2e-16 is one unit in
  the last place of a value near 1.
* **The disagreement starts between step 10 and step 20, exactly where contacts first appear**
  (0 contacts, then 72). From then on 141 to 149 of the 265 values differ.
* **The 9 arm and gripper joints (`qpos` 0 to 8) still agree to 5.6e-15 after 5000 steps.** The
  differences are in the free objects resting on the shelf (indices 30 to 63 and 100 to 133).
* Those objects rest in contact. Their velocities are solver noise at about 1e-4 m/s (the largest
  `|qvel|` on the host at 5000 steps is 3.1e-4), and the two builds do not agree on that noise: a
  `qvel` difference of 4e-4 is about the size of the values themselves, and some have opposite
  signs. Positions differ by up to 3.3e-6 (for example the x coordinate of one resting object is
  0.7300000 on the host and 0.7299998 on QNX). I did not look for a physical meaning in those
  velocities.
* **Guess, not verified:** different floating-point operation order in the contact solver between the
  two builds (this port: qcc 12.2, AVX off; the host wheel's compiler and AVX setting were not
  inspected). I did not test this. The result is not bit-reproducible across the two builds once
  contacts exist, and any comparison of the two must use a tolerance.
* Wall time for the step loop, 5000 steps: 2.2 s on the host, 6.1 s in the QEMU guest. The guest
  shared a loaded laptop and runs through KVM, so this says nothing about QNX itself.

The table was recorded with the first x86_64 build; the committed `build.sh` later rebuilt binaries
with the same SHA-256 (see Build). As a last check, with those rebuilt binaries (copied to the guest
and compared by `cksum` with the host copies), the current `main` and the bundle `make_bundle.sh`
produces now (scene stored as `data/scene.xml`), 1000 steps gave exactly the same numbers again:

```
version  same | 4.1.0 | 4.1.0
model    same | nq=142 nv=123 nu=8 nbody=40 ngeom=171 nmesh=94 nkey=1 dt=0.001
steps    same | 1000 time 1.0000000000000007 ncon 72
max |qpos diff| = 2.974e-06 at index 55
max |qvel diff| = 2.301e-04 at index 48
rows bit-identical: 117 of 265
```

The host output for the new scene is bit-identical (265 of 265 values) to the host output recorded
for the old one, so the earlier rows still describe the current scene.

### aarch64le

Guest: QNX 8.0.0 for the QEMU `virt` board (`uname`: `QNX localhost 8.0.0 2026/10/30-09:09:47EDT
QEMU_virt aarch64le`), `qemu-system-aarch64` 8.2.2, machine `virt-4.2`, CPU `cortex-a57`, 2 CPUs,
1 GB, **TCG (full emulation, no KVM)**, so the host's x86_64 CPU is not running the guest's code
natively. Run with `ram_image_aarch64le.sh`, see "Why a RAM image".

Same model and keyframe as above, host `mujoco` 4.1.0 against `mjtest` in that guest:

| Steps | Contacts | max abs diff qpos | max abs diff qvel | Identical values |
| ---: | ---: | ---: | ---: | ---: |
| 1 | 0 | 2.2e-16 | 3.5e-18 | 237 |
| 10 | 0 | 2.2e-16 | 6.9e-18 | 239 |
| 20 | 72 | 1.4e-06 | 3.1e-04 | 124 |
| 100 | 72 | 1.3e-06 | 2.4e-04 | 118 |
| 1000 | 72 | 3.0e-06 | 2.3e-04 | 118 |

Same pattern as x86_64: the model, step count, simulated time and contact count match exactly at
every step count, the two agree to rounding before contact, and they differ by solver noise on the
resting objects once contacts exist. The two QNX builds agree with each other far more closely than
either agrees with the host:

| Steps | max abs diff qpos, x86_64 guest vs aarch64le guest | max abs diff qvel | Identical values |
| ---: | ---: | ---: | ---: |
| 1 | 2.5e-21 | 2.6e-18 | 253 |
| 10 | 3.4e-21 | 1.0e-17 | 256 |
| 20 | 8.5e-22 | 8.7e-18 | 251 |
| 100 | 9.9e-22 | 2.2e-17 | 251 |
| 1000 | 2.0e-14 | 7.2e-13 | 240 |

The host's `mujoco` wheel, then, is the odd one out, not one of the two QNX builds (same guess as
above for the cause, still unverified). The same 1, 10 and 1000 step counts were run again by
`ram_image_aarch64le.sh` end to end (build the image, boot, collect); its output is bit-identical to the
manual runs (265 of 265 values, three step counts). Wall time for 1000 steps was 19.7 s in the
aarch64le guest (TCG) and 0.70 s in the x86_64 guest (KVM): a measure of QEMU's emulation cost on a
loaded laptop, nothing about QNX or about a Cortex-A57.

#### Why a RAM image (what blocks the standard aarch64le image)

`mkqnximage --build` for the QEMU aarch64le target (the stock options) exits 0 but prints `Warning:
Host file 'sbin/devb-virtio' missing`. The generated `ifs.build` (line 90) starts `devb-virtio`, the
driver the standard image uses to reach its system disk, and this SDP 8.0 does not ship it for
aarch64le (`find` over the whole SDP finds only its help page, no binary; `devb-ahci`, `devb-nvme`,
`devb-ram` and others are there). I did **not** boot the standard image: with no disk driver its system
partition cannot be mounted, and I judged a disk-driver swap (for example `devb-nvme` with a QEMU
NVMe device) a larger and riskier change than the 45 minutes allowed. That swap was not tried.

`ram_image_aarch64le.sh` avoids the disk: `mkifs` packs the C library, libc++, `libmujoco.so`,
`mjtest`, the scene bundle and a PL011 serial console driver (`devc-serpl011 -e -F 0x9000000,33`,
the same line as the SDP's own `ifs.build` for this board) into one boot image, and a script on the
serial console runs `mjtest` and prints; the host reads the QEMU serial log. There is no network
and no disk in that image, so the arm records cannot be exchanged with the guest: `wfs-plant` is
built for aarch64le but was **not run** there. The SDP does have `io-sock` and the
`devs-vtnet_pci.so` / `devs-vtnet_mmio.so` network drivers for aarch64le, so a RAM image with a
network stack that runs `wfs-plant` is the obvious next step; it was not tried.

```
ports/mujoco-qnx/build.sh aarch64le
sh ports/mujoco-qnx/make_bundle.sh $HOME/ports/serve/bundle.tar
ports/mujoco-qnx/ram_image_aarch64le.sh $HOME/ports/serve/bundle.tar <result-dir> 1 10 100 1000
python mjref.py compare host_1000.txt <result-dir>/aarch64le_1000.txt
```

(About 3 minutes of waiting for the three step counts above at TCG speed; `WFS_RAM_TIMEOUT_S`
limits the wait.)

## The plant prototype (`plant/plant.c`)

`wfs-plant` is `host/plant/plant.py --lockstep` as a QNX process: one `mj_step` (the scene's 1 ms)
per valid command, no clock read. It speaks the link in `technical-doc` 6.4 with the records of
`qnx/common/ipc.h`, so `wfs-armdrv` in a guest could be pointed at `127.0.0.1` the same way it is
pointed at the host plant.

| Part of the protocol | `wfs-plant` |
| --- | --- |
| Command in | UDP to the command port (default 47001): one `wfs_arm_cmd_t`, 88 bytes. Checked: size, `type`/`version`, `mode` 0 or 1, every value finite. A datagram that fails is counted and dropped, nothing is sent |
| State out | UDP to the **sender's IP** at the state port (default 47002; not the sender's own port), one `wfs_arm_state_t`, 192 bytes: tick, `req_id` echoed, `q`, `qd`, `tau`, grip width, flags (`ENABLED`, `GRIP_CONTACT`) |
| Stepping | Exactly one `mj_step` per valid command, then one reply. No clock; the run depends only on its inputs |
| Frames (TCP link, camera images) | **Not implemented.** Rendering needs the OpenGL renderer, which this build leaves out (patch 0003) because the target has no GL |
| `--realtime` (wall-clock pacing) | **Not implemented**; lock-step only. `--lockstep` is accepted and ignored |
| Physics set-up | Copied from `plant.py`: joint, actuator and finger names, gripper actuator gain/bias zeroed, finger pad contact parameters, position and torque modes by swapping actuator gain/bias rows, torque clipped to the actuator's `forcerange`, the 5000 / 20 grip PD law with a 0.10 m/s setpoint slew, reset to `WFS_ARM_PARK_Q` with 300 settle steps |

```
wfs-plant --scene FILE [--bind IP] [--cmd-port N] [--state-port N] [--exit-after N]
```

Environment: `WFS_SCENE`, `WFS_PLANT_CMD_PORT`, `WFS_PLANT_STATE_PORT`, the names `plant.py` uses.
`--exit-after N` (new here, for tests) stops after N replies. The banner and the final
`plant: N replies, M bad datagrams` line go to stderr. Built with `-ffp-contract=off` so that
aarch64 does not fuse multiply-adds in the plant's own arithmetic.

### How it was tested

Guest: the same stock QNX 8.0 x86_64 image as above. The host side was the project's own code:
`plantcheck.py` imports the packing code of `host/plant/bridges.py` (`ArmCmd`, `ArmState`), so the
bytes on the wire are the ones the host plant's real client sends. QEMU's user-mode network forwards
a host UDP port to the plant (`hostfwd=udp::47401-:47001`); the guest sees the sender as
`10.0.2.2`, which is where the reply goes (state port 47402 on the host).

```
# host: the command sequence (1000 ticks, same shape as tests/py/test_plant_determinism.py: position
# targets while the gripper closes, then torques, then a position hold), and the host plant on it
python plantcheck.py cmds 1000 > cmds.txt
python plantcheck.py ref cmds.txt <scene.xml> > host_states.txt      # needs mujoco; WFS_ARM_MODEL_DIR if needed

# guest: start the plant (the scene is the bundle's data/scene.xml)
LD_LIBRARY_PATH=/data/mj/lib /data/mj/bin/wfs-plant --scene /data/mj/data/scene.xml \
    --bind 0.0.0.0 --state-port 47402 --exit-after 1000

# host: drive it over UDP and compare
python3 plantcheck.py drive cmds.txt 127.0.0.1 47401 47402 > guest_states.txt
python plantcheck.py compare host_states.txt guest_states.txt
```

Measured, 1000 ticks, all 1000 answered in order:

```
states compared: 1000; tick or req_id mismatches: 0; flag mismatches: 0
max |q    diff| over all ticks = 3.553e-15
max |qd   diff| over all ticks = 4.263e-14
max |tau  diff| over all ticks = 1.273e-11
max |grip diff| over all ticks = 4.163e-17
```

This is as close as the arm joints were in `mjtest` (5.6e-15 there too): the state reply carries only
the arm and the gripper, and those agree to rounding, while the 3e-6 / 4e-4 differences in `mjtest`
were in the resting objects, which the reply does not report. The host plant, run twice on the same
sequence, gives identical output (0 difference), so the host side is itself repeatable. The `flags`
field is 1 (`ENABLED`) in every row on both sides, **so the `GRIP_CONTACT` flag was never set and
that path was not compared**. Grasping an object, the case that does contact, was not tested.

Other checks, in the same guest:

* Five datagrams that must be refused (one byte short, wrong type, wrong version, mode 7, a NaN
  position), then one good command: one reply, to the good one (`req_id` 99, tick 1), none for the
  others. `plant: 1 replies, 5 bad datagrams` on exit.
* `tools/plant_probe` (the repository's own guest-side client, built with `qcc ... -lsocket`),
  1000 commands to the plant on `127.0.0.1` inside the guest: 1000 answered, 0 lost. Round trip, in
  QEMU on the loaded laptop (so not a QNX timing): minimum 421 us, median 868 us, mean 1336 us, 99th
  percentile 9576 us, maximum 11870 us.

## What remains

* Run `wfs-plant` in the aarch64le guest. It builds, but the RAM image has no network stack to carry
  the UDP link, so it was not run there. Add `io-sock` and `devs-vtnet_pci.so` (both in the SDP) to
  the RAM image, or boot the standard image with a disk driver the SDP does have. Neither tried.
* Wire `wfs-plant` to `wfs-armdrv` and `/dev/arm0` inside one image that also holds the `wfs-*`
  processes. The link is the same and `wfs-armdrv` is not changed, but the combination was not run.
* Frames (needs a renderer that works without GL, or a software GL, neither tried) and the
  wall-clock `--realtime` mode (so the plant can run at 1 kHz on its own clock, without the
  controller stepping it).
* Grasp contact through the plant: compare a sequence that closes the gripper on an object, so the
  `GRIP_CONTACT` flag and contact forces are exercised.
* Put the library (7 MB), `mjtest` and `wfs-plant` into the QNX image through `tools/mkimage.sh`, so
  the guest does not need `curl` and a 128 MB `/data` disk. Not done here: that file is outside this
  lane.
* Tell upstream: patches 0001 to 0003 are small and guarded, and could be offered to
  `google-deepmind/mujoco` as they are.

## Licence

MuJoCo is Apache-2.0; `LICENSE.mujoco` is the licence file of the 4.1.0 tag, unchanged. That tag
has no `NOTICE` file (checked with `git ls-tree`), so there is nothing further to carry. The patches and `build.sh`, `qnx-toolchain.cmake`,
`mjtest.c`, `mjref.py`, `make_bundle.sh`, `ram_image_aarch64le.sh`, `plant/plant.c` and
`plant/plantcheck.py` are WorldFS code under this repository's MIT licence. The
dependency licences are in the table above.
