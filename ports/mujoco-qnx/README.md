# MuJoCo 4.1.0 for QNX SDP 8.0 (feature P1-18, "Plant on QNX")

Status, 2026-12-09/10, measured on this laptop and in a QEMU guest. Nothing here is certified,
and no timing in this file is a QNX timing claim.

| Stage | Result |
| --- | --- |
| 1. Source | Done. MuJoCo tag 4.1.0, the same version the host pins (`mujoco==4.1.0`, `host/requirements.txt`) |
| 2. Core library for QNX x86_64 | Done. `libmujoco.so.4.1.0`, 0 build errors, 3 small patches (below) |
| 3. Headless test program, run in the QNX QEMU guest, compared with the host | Done. 14 step counts compared; arm joints agree to 5.6e-15 after 5000 steps; resting objects differ by up to 3.3e-6 in position and 4.2e-4 in velocity (see Results) |
| 4. aarch64le | Built, 0 errors, **and run** in a QNX 8.0 aarch64le QEMU guest (full emulation, no KVM) from a RAM-only boot image, because this SDP has no disk driver for that target. 5 step counts (1 to 1000); against the host the differences are the same size as x86_64's, and against the x86_64 guest they are at most 2.0e-14 (`qpos`) and 7.2e-13 (`qvel`) (see Results, "aarch64le") |
| 5. Plant prototype `wfs-plant` (`plant/plant.c`) | Built for both targets (0 errors, `-Wall -Wextra -Werror`). **Run** in the x86_64 guest and, since round 2, in the aarch64le guest: 1000 lock-step ticks over UDP from the host's own client code, state replies match the host plant to 3.6e-15 (x86_64) and 4.6e-15 (aarch64le) in `q`, 4.3e-14 and 1.5e-13 in `qd`, 1.3e-11 and 5.2e-11 in `tau` (see "The plant prototype"). Lock-step only: no wall-clock mode, no frame link |
| 6. Networking in the aarch64le RAM image (round 2) | Done. `io-sock` with the SDP's `devs-vtnet_mmio.so`, nothing missing from the SDP (see "Networking in the RAM image"). `wfs-plant` answered 1000 of 1000 and 2800 of 2800 ticks sent from the host through QEMU's user-mode network |
| 7. Grip comparison over one full pick (round 2) | Done for one flat object (the gear): approach, grasp contact, lift, hold, 2800 ticks, on the host, the x86_64 guest and the aarch64le guest. The contact flag is identical on every tick on all three. Joint state agrees to 6e-15 up to tick 1600 (before contact); afterwards the largest differences are 1.1e-5 rad in `q` and 7.6e-3 rad/s in `qd`, from torque steps in the lift that fall one tick apart on the three platforms. Round 3 found what the steps are (see "What the torque steps are") |
| 8. Torque steps, pose message, second object (round 3) | The steps are a contact-manifold change between a pad and the gear, whose tick depends on rounding. `wfs-plant` now answers a pose request (`plant/pose_msg.h`). The gear and a vial were each picked twice on every platform: each platform repeats itself bit for bit, and the final object poses of the three platforms agree to 0.8 micrometre (gear) and 0.1 mm (vial, against the host) (see "Object pose" and "Second object") |
| 9. `wfs-plant` and `wfs-armdrv` together (round 3) | Run once, in the aarch64le QEMU guest only: `ram_image_aarch64le.sh --arm N` boots an image with the plant and the repository's own `wfs-armdrv`, and a probe writes N commands through `/dev/arm0`; 200 of 200 were accepted and answered (see "Plant and driver in one image"). Not the full `wfs-*` set, not run in the x86_64 guest |

What this is **not**: it ran in the stock QNX 8.0 QEMU image (x86_64) or RAM-only images (aarch64le),
never in an image holding all nine `wfs-*` processes, and it sends no camera frames. "Plant fully on
target" (the second half of P1-18) is a prototype, not finished. See "What remains".

The code here is C++ third-party code, kept outside `qnx/`. `qnx/` stays C11 with no external
library (CLAUDE.md sections 3 and 5.6). The C files here, `test/mjtest.c` and `plant/plant.c`, are
ours: C11, they include `qnx/common/config.h` and `ipc.h` read-only for the record layouts, and
they link `libmujoco.so`, which is why they live here and not under `qnx/`.

## Files

| File | What |
| --- | --- |
| `build.sh` | Fetches, patches and builds the core library plus `mjtest`, `wfs-plant`, `armprobe` and (from `qnx/armdrv`, the root Makefile's flags) `wfs-armdrv`, for `x86_64` or `aarch64le`. Everything lands under `$HOME/ports`, outside the repository |
| `qnx-toolchain.cmake` | CMake toolchain file for qcc. The SDP has none for CMake, so this is written here (CMake 4.5.1 already knows QNX; the file only names the compilers and variants) |
| `patches/0001..0003` | The only changes to MuJoCo source. `git apply` format |
| `test/mjtest.c` | Loads a model with `mj_loadXML`, steps N times, prints every `qpos` and `qvel` with `%.17g` |
| `mjref.py` | The same run on the host with the Python `mujoco` package, and a row-by-row comparison |
| `make_bundle.sh` | Packs the arm scene and every file it loads into one tar for the guest |
| `ram_image_aarch64le.sh` | Builds a RAM-only QNX aarch64le boot image with `mkifs`, boots it in `qemu-system-aarch64` and collects `mjtest` output from the serial console. With `--plant CMDS` it adds the network stack, starts `wfs-plant` in the guest and drives it with a command file from the host (`WFS_RAM_POSE_OBJECTS` names objects whose pose is asked for at the end). With `--arm N` it runs `wfs-plant`, `wfs-armdrv` and `armprobe` together in the guest. Stops only the QEMU it started |
| `plant/plant.c` | `wfs-plant`: the simulated world as one QNX process, lock-step UDP, same protocol as `host/plant/plant.py`, plus the pose request (C11, about 460 lines) |
| `plant/pose_msg.h` | The pose request and reply records (message type `WFS_MSG_BASE + 0x44`), documented in the header |
| `plant/armprobe.c` | A client of `/dev/arm0` for the plant-and-driver image: enables the driver, writes N hold commands, waits for each tick's state, prints round trips and the driver's status |
| `plant/plantcheck.py` | Test driver for `wfs-plant`: writes the command sequence or one full pick, runs the host plant on it, drives a plant over UDP, asks for object poses, sends malformed datagrams, compares two state files (optionally per window of ticks) and final poses. Standard library plus `host/plant/bridges.py`; only `cmds`, `pick` and `ref` need `mujoco` |
| `plant/test_plantcheck.py` | pytest checks of the pose message layout and of the pose and comparison helpers (no `mujoco`, no guest) |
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
machines.) The programs built from this folder and `qnx/armdrv` by the same script in round 3
(`wfs-plant` changed in round 3 for the pose message and for IPC version 2, `armprobe` and
`wfs-armdrv` are new; `wfs-armdrv` is from `main` at 319c755, which added `arm_link.h`), x86_64:

```
e9a6ae82aee3b21b3d9b8c674de12c9fd6054247ab1c8787e9a058b7f1f3417d  bin/wfs-plant
df5ffef3f060af60f0b1109832e79625bfbac7cc638da254367731e25f161345  bin/armprobe
b3a78aef297de8c106010b4a1199bbd72b816a4046fe6a3ff0bc21850a988e8e  bin/wfs-armdrv
```

The aarch64le build, from the same script:

```
cc3b4d431bd63f719d84737f2389c09fdd8689940fcb6208259bdc3e80a65dc5  bin/mjtest
fe1a86f31c5b8a242a79d3b763a24887e2047a5e5b2e91106a0b26842e822814  bin/wfs-plant
353eac6193a3f2eb475c437150bd8b62e55e8eb2e3de1156cb4f21152148a0b5  bin/armprobe
d1f50dcd915d7b520ef131315549da35f9f78599748df368a33fc70adad1e5b0  bin/wfs-armdrv
355356d5206b97108eae9acb1b7a15b7c85006e5fd1b8222a182a93a21484ff6  lib/libmujoco.so.4.1.0
```

`libmujoco` and `mjtest` are unchanged since round 1 (same hashes after a re-run of `build.sh` in
round 3, both targets). The `wfs-plant` hashes of rounds 1 and 2 (`92c3bb60...`, `31fb550a...`) are
superseded.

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
serial console runs `mjtest` and prints; the host reads the QEMU serial log. There is no disk in
that image. In round 1 there was no network either, so `wfs-plant` could not be run there; round 2
added the network stack (next section).

```
ports/mujoco-qnx/build.sh aarch64le
sh ports/mujoco-qnx/make_bundle.sh $HOME/ports/serve/bundle.tar
ports/mujoco-qnx/ram_image_aarch64le.sh $HOME/ports/serve/bundle.tar <result-dir> 1 10 100 1000
python mjref.py compare host_1000.txt <result-dir>/aarch64le_1000.txt
```

(About 3 minutes of waiting for the three step counts above at TCG speed; `WFS_RAM_TIMEOUT_S`
limits the wait.)

#### Networking in the RAM image (round 2)

What the SDP 8.0 ships for aarch64le, checked under `$QNX_TARGET/aarch64le` before use. **Nothing
was missing** for networking (the only missing driver is still `devb-virtio`, above):

| Piece | Path in the SDP | Used for |
| --- | --- | --- |
| `io-sock` | `sbin/io-sock` | the network stack (replaces `io-pkt`) |
| virtio network driver, MMIO | `lib/dll/devs-vtnet_mmio.so` (the PCI one, `devs-vtnet_pci.so`, is there too) | the `virtio-net-device` QEMU gives the `virt` board |
| `mods-fdt.so` | `lib/dll/` | device tree helper that `io-sock -m fdt` loads |
| `ifconfig`, `if_up` | `sbin/ifconfig`, `usr/sbin/if_up` | bring the interface up |
| `libsocket.so.4` | `lib/` | the socket calls of `wfs-plant` |

The standard image starts it as `io-sock -m phy -m pci -m usb -m fdt -d vtnet_mmio`, then
`if_up -p -r 20 vtnet0`. The RAM image starts `io-sock -m fdt -d vtnet_mmio` and then gives the
interface a fixed address (`ifconfig vtnet0 inet 10.0.2.15 netmask 255.255.255.0 up`, QEMU's
user-mode network, no DHCP). Getting `io-sock` to start took five tries, each stopped by a missing
prerequisite that the stock image already has and a bare RAM image does not. The four things to add:

1. `slogger2` running (`io-sock` logs through it; wait for `/dev/slog`).
2. The `random` service running (wait for `/dev/random`), and for it `libqcrypto`, `libcrypto`,
   `qcrypto-openssl-3.so`, `libqh`, `libregex`.
3. A `/etc/qcrypto.conf` naming the crypto provider (`openssl-3 tags=*`; written inline in the
   image).
4. The real `bin/waitfor` program. The round-1 image only had a link under that name.

`ram_image_aarch64le.sh --plant CMDS` does all of this, adds `wfs-plant`, and has QEMU forward a
host UDP port into the guest (`hostfwd=udp:127.0.0.1:47411-:47001`; `WFS_RAM_FWD_PORT`). The guest
sees the sender as `10.0.2.2` and `wfs-plant` answers to that address at the state port 47412
(`WFS_RAM_STATE_PORT`):

```
ports/mujoco-qnx/ram_image_aarch64le.sh --plant cmds.txt $HOME/ports/serve/bundle.tar <result-dir>
# writes <result-dir>/aarch64le_plant_states.txt (the states the plant sent back)
python plantcheck.py compare host_states.txt <result-dir>/aarch64le_plant_states.txt
```

Measured, QEMU on the loaded laptop: the plant was up about 60 s after power-on and the whole run
(boot, network, 1000 ticks) finished after about 65 s of waiting, which is TCG start-up and
emulation cost, not a QNX number. The guest printed `plant: 1000 replies, 0 bad datagrams`.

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
field is 1 (`ENABLED`) in every row on both sides, **so the `GRIP_CONTACT` flag was never set in
this sequence**. Grasping an object, the case that does contact, is the next section.

Other checks, in the same guest:

* Five datagrams that must be refused (one byte short, wrong type, wrong version, mode 7, a NaN
  position), then one good command: one reply, to the good one (`req_id` 99, tick 1), none for the
  others. `plant: 1 replies, 5 bad datagrams` on exit.
* `tools/plant_probe` (the repository's own guest-side client, built with `qcc ... -lsocket`),
  1000 commands to the plant on `127.0.0.1` inside the guest: 1000 answered, 0 lost. Round trip, in
  QEMU on the loaded laptop (so not a QNX timing): minimum 421 us, median 868 us, mean 1336 us, 99th
  percentile 9576 us, maximum 11870 us.

### The same 1000 ticks in the aarch64le guest (round 2)

Same command file and the same host states as above, `wfs-plant` built for aarch64le, run in the
RAM image through `ram_image_aarch64le.sh --plant` (QNX 8.0.0 `QEMU_virt aarch64le`, TCG, so QEMU
numbers, not a Cortex-A57 or QNX timing). 1000 of 1000 answered in order, 0 bad datagrams:

```
states compared: 1000; tick or req_id mismatches: 0; flag mismatches: 0
max |q    diff| over all ticks = 4.607e-15
max |qd   diff| over all ticks = 1.541e-13
max |tau  diff| over all ticks = 5.184e-11
max |grip diff| over all ticks = 5.551e-17
GRIP_CONTACT in A: set on 0 ticks / in B: set on 0 ticks
```

That is 1.3 to 4 times the x86_64 guest's differences (3.6e-15, 4.3e-14, 1.3e-11), all still at
rounding size.

### Grip comparison: one full pick

`plantcheck.py pick` writes one pick of the gear on the shelf as a command file of 2800 ticks, in
position mode with a cosine joint-space interpolation between three joint poses (park, above the
gear, at the gear). The two poses above the shelf come from a damped least-squares inverse
kinematics on the model with `mj_jac` (hand z axis down, fingers closing along world y, pad centre
over the object), seeded from the host plant's own `OLD_HOME_Q`. It is a **test sequence for the
plant, not the planner** (`qnx/plan/`), and it was only run for a flat gear.

| Ticks | Phase | Gripper |
| ---: | --- | --- |
| 1 to 1000 | park pose to 12 cm above the gear | open (0.08 m) |
| 1001 to 1500 | down to 1.2 cm above the gear's centre | open |
| 1501 to 1600 | settle | open |
| 1601 to 2000 | close, 20 N | closing; contact first reported at tick 1696 |
| 2001 to 2600 | lift back to 12 cm above the gear's start | closed |
| 2601 to 2800 | hold | closed |

```
python plantcheck.py pick <scene.xml> gear > pick_cmds.txt          # needs mujoco
python plantcheck.py ref pick_cmds.txt <scene.xml> gear > host_pick.txt
# x86_64 guest: wfs-plant as in "How it was tested", --exit-after 2800
# aarch64le guest: ram_image_aarch64le.sh --plant pick_cmds.txt ...
python plantcheck.py compare host_pick.txt <guest_states> 200
```

Measured, 2800 ticks each, all answered in order on both guests, no tick or `req_id` mismatch (the
aarch64le guest printed `plant: 2800 replies, 0 bad datagrams`). **The `GRIP_CONTACT` flag was set
on the same 1105 ticks on all three (ticks 1696 to 2800, without a gap): it differs on 0 ticks in
every pair.** Worst difference over all ticks. These are QEMU numbers: the x86_64 guest ran under
KVM, the aarch64le guest under TCG, both on the loaded laptop:

| Pair | max abs diff `q` (rad) | `qd` (rad/s) | `tau` (N m) | grip width (m) |
| --- | ---: | ---: | ---: | ---: |
| host vs x86_64 guest | 7.6e-06 | 7.6e-03 | 2.52 | 1.6e-04 |
| host vs aarch64le guest | 7.6e-06 | 7.6e-03 | 2.52 | 1.6e-04 |
| x86_64 guest vs aarch64le guest | 1.1e-05 | 7.6e-03 | 2.52 | 3.1e-04 |

Worst difference per window of 200 ticks, host against the aarch64le guest (the other two pairs
have the same shape; the full tables are the output of `compare ... 200`):

| Ticks | `q` | `qd` | `tau` | grip |
| --- | ---: | ---: | ---: | ---: |
| 1 to 1600 (approach, settle) | 4.4e-16 | 6.1e-15 | 1.8e-12 | 1.4e-17 |
| 1601 to 2000 (closing, contact from 1696) | 1.5e-06 | 8.8e-05 | 2.7e-02 | 1.8e-06 |
| 2001 to 2400 (lift, the two events) | 7.6e-06 | 7.6e-03 | 2.5 | 1.6e-04 |
| 2401 to 2800 (end of lift, hold) | 9.5e-09 | 1.2e-06 | 4.4e-04 | 5.9e-07 |

Reading it:

* **Before any contact the three agree to rounding** (ticks 1 to 1600, a 1.6 s approach with the
  gripper open): `q` to 4.4e-16, `qd` to 6.1e-15.
* Differences appear with contact, as in `mjtest`, but small: the closing phase differs by at most
  2.5e-6 rad in `q` and 1.2e-4 rad/s in `qd`.
* **The largest differences, in the lift, come from two events that fall one tick apart on the
  three runs.** In all three runs the joint-3 torque steps by about -2.5 N m in a single tick and
  recovers over about 4 ticks. The first step is at tick 2094 on the host, tick 2093 in the x86_64
  guest and tick 2095 in the aarch64le guest (-0.863 to -3.383 N m); the second, 157 ticks later,
  is at tick 2251 / 2250 / 2252 (-2.49 N m). (The round-2 text of this file also said the grip
  width jumped "from 0.7 mm to 1.3 mm to 2.8 mm" there. That came from a mislabelled column and was
  wrong: the width is about 59.98 mm while the gear is held, and it narrows by about 0.16 mm per
  tick after the event, host values.) The tick offset alone gives the 2.52 N m and 7.6e-3 rad/s
  maxima: a state that steps and a copy of it one tick later differ by the whole step for one
  tick. Two later steps (+2.40 N m at tick 2476, +2.35 N m at tick 2625) fall on the **same** tick
  on all three, and from tick 2401 on the three agree to 4.4e-4 N m in `tau`. Round 3 found what
  the events are: next section.
* What this does and does not show: the plant's *reported* state (arm, gripper, contact flag)
  follows the host's through approach, grasp and lift on both QNX builds, with the contact flag on
  the same tick. Where the gear ended is in "Object pose" below.

### What the torque steps are (round 3)

Found on the host with a script that runs the same 2800 commands and prints the gear's contacts
(not committed; the numbers below are what it printed). The guests' contact lists were **not**
observed, only their `tau`.

* Every step is a change in the **contact manifold between one pad and the gear**. MuJoCo
  describes a box pad pressed on a cylinder by up to four contact points. On the host the number
  of gear contact points on one pad goes 2 -> 1 at tick 2093 and 1 -> 4 at tick 2094, and the
  joint-3 torque steps at tick 2094. The second event is the same: 3 -> 1 at ticks 2249 to 2250,
  1 -> 4 at tick 2251, the step at tick 2251. The two later steps (+2.40 and +2.35 N m, ticks 2476
  and 2625) are the other pad: 2 -> 4 at 2476 and 1 -> 4 at 2625. All four steps are the tick on
  which a single-point manifold turns into the full four-point one.
* Why that is a torque step: for that tick the pad force is not balanced, the arm's position
  servo (`tau = kp (target - q) - kv qd`, joint 3 has `kv` 350 N m s/rad) answers the resulting
  velocity change in one tick, and 2.52 N m is a `qd` step of about 7.2e-3 rad/s.
* Why the tick differs between platforms: the tick of the switch depends on rounding. On the host,
  adding 1e-15 rad to the first joint target moves the steps by one tick, and 1e-12 rad moves them
  by two or three. The x86_64 guest has them one tick early and the aarch64le guest one tick late,
  which is the size of a rounding difference, not of a physical one.
* Repeatability: each platform repeats itself exactly. Run twice, the host, the x86_64 guest and
  the aarch64le guest each gave byte-identical state files for the gear pick and for the vial
  pick (below), so the offsets are fixed by the platform, not by timing or load.
* What I did not establish: what makes the pad lose three of its four points just before the
  switch (a slow tilt of the gear in the grip is a guess, not tested), and where in MuJoCo's
  contact code the platforms' rounding first differs.

### Object pose: the pose message (round 3)

The state reply carries no object pose, so `wfs-plant` answers a second request, defined in
`plant/pose_msg.h` and not in `ipc.h` (that file is protected; the type code `WFS_MSG_BASE + 0x44`
is unused in it).

| Part | Content |
| --- | --- |
| Request | `wfs_pose_req_t`, 40 bytes: the header (`type` `0x0444`, `version`, `req_id`) and a 32-byte NUL-terminated body name. Sent to the command port |
| Reply | `wfs_pose_reply_t`, 72 bytes, type `0x8444` (request type with the reply bit): header, `int32 err`, `uint32 tick`, `double pos[3]`, `double quat[4]` (w, x, y, z; the free joint's own order). Sent to the sender's IP at the state port, like the state reply |
| `err` | 0 found; `ENOENT` no free-joint body of that name; `EINVAL` the name has no NUL in its 32 bytes (checked before the name is looked up) |
| Effect | None on the model: it does not step. `tick` is the number of steps the plant has taken, as in the state reply. `--exit-after N` counts it as a reply |

`plantcheck.py ref CMDS SCENE OBJECT...` and `drive CMDS HOST CMD_PORT STATE_PORT OBJECT...` print
one `pose NAME tick x y z qw qx qy qz` line per object (17 significant digits), and `compare`
prints the position difference and the rotation angle between the two final poses.
`WFS_RAM_POSE_OBJECTS="gear"` does the same in `ram_image_aarch64le.sh --plant`. The pytest file
`plant/test_plantcheck.py` checks the layout (9 tests).

The gear's final pose, tick 2800, after the pick of "Grip comparison" (QEMU numbers for the
guests: x86_64 under KVM, aarch64le under TCG, loaded laptop):

| Pair | Position difference | Rotation difference |
| --- | ---: | ---: |
| host vs x86_64 guest | 7.6e-07 m | 3.7e-05 rad |
| host vs aarch64le guest | 2.3e-07 m | 1.9e-05 rad |
| x86_64 guest vs aarch64le guest | 5.5e-07 m | 1.8e-05 rad |

The gear ends at (0.73182, -0.14945, 0.21511) m on all three: under a micrometre apart, although
the steps above are one tick apart.

### Second object: the vial (round 3)

The same pick, commanded for the `vial` body (`plantcheck.py pick SCENE vial`; the scene's other
free object of a different shape, a tube). Same 2800 ticks and the same command file on all
platforms, all answered in order, no tick or `req_id` mismatch, contact flag set from tick 1873 on
all three and different on 0 ticks in every pair. Worst difference over all ticks, then the final
pose (QEMU numbers for the guests):

| Pair | `q` (rad) | `qd` (rad/s) | `tau` (N m) | grip (m) | Pose position | Pose rotation |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| host vs x86_64 guest | 7.2e-05 | 1.5e-03 | 0.75 | 2.5e-04 | 9.4e-05 m | 1.0e-02 rad |
| host vs aarch64le guest | 7.8e-05 | 1.6e-03 | 0.79 | 2.5e-04 | 9.9e-05 m | 9.7e-03 rad |
| x86_64 guest vs aarch64le guest | 7.0e-06 | 3.3e-04 | 0.15 | 5.0e-06 | 6.0e-06 m | 4.0e-04 rad |

The vial is the harder case: against the host the final pose differs by about 0.1 mm and 0.6
degrees (1e-2 rad), where the gear differed by under a micrometre. The two guests are 6
micrometres and 4e-4 rad apart, so the host is again the odd one out, as in `mjtest`. The vial
ends at (0.5918, -0.0995, 0.1866) m on the host. Before contact the three agree to rounding (`q`
differs by 5.6e-17 at tick 700). Two objects are not a survey: a round object on its side, a
fragile one or one that slips were not tried.

### Plant and driver in one image (round 3)

`ram_image_aarch64le.sh --arm N <bundle.tar> <result-dir>` builds a RAM image (aarch64le) with the
network stack, `wfs-plant`, the repository's `wfs-armdrv` (built by `build.sh` from `qnx/armdrv`,
unchanged) and `armprobe`. It runs everything inside the guest, with nothing from the host: the
guest brings up `lo0` (127.0.0.1), starts `wfs-plant --bind 127.0.0.1` (its banner goes to a file
in `/dev/shmem`, which the script waits for), starts `WFS_HOST_ADDR=127.0.0.1 wfs-armdrv`, waits
for `/dev/arm0`, and `armprobe N` writes N hold-the-park-pose commands through `/dev/arm0`, waiting
for each tick's state before the next. Each command crosses the driver, the UDP link and one plant
step. `tools/mkimage.sh` is not touched; this is a recipe next to the other two modes.

Measured, 200 commands, QEMU `virt` aarch64le under TCG on the loaded laptop, three successful
runs (a fourth attempt, the first, failed on my own mistake, a `$(...)` in the guest script: this
image has no pipe service, so ksh stopped with "can't create pipe"). The first two ran the
driver as of `main` at e9d6440, the third the one after the merge of 319c755 (`arm_link.h`, the
driver's hardware-or-plant link); the printout below is from the second:

```
armprobe: opened /dev/arm0, enabled 1, braked 0, link_ok 0, fault 1
armprobe: 200 commands accepted, 0 refused, 0 without a state; last state tick 200, flags 0x1, worst |q - park| 6.379e-03 rad
armprobe: round trip over 200 commands (this machine's clock): min 20964 us, median 44502 us, max 108564 us; 99 of the states carried FAULT
armprobe: status at the end: enabled 1, braked 0, link_ok 0, fault 1, rejected 0, link_age_ms 40
```

The third run, with the merged driver (hashes above), gave the same result: 200 accepted, 0
refused, 0 without a state, last tick 200, worst `|q - park|` 6.379e-03 rad, round trip min
21355 us, median 36719 us, max 86754 us, 97 of 200 states with FAULT, `link_age_ms` 38 at the end.

What this shows: `wfs-armdrv` started, attached `/dev/arm0`, answered `devctl` ENABLE and STATUS,
accepted all 200 `write()` calls and served each tick's state through `read()`, with the plant
reached over UDP on the loopback interface. Every state had its tick (200 of 200). Under the hold
the arm sits 6.4e-3 rad from the park pose in the worst joint, the same in both runs (not
investigated). It is the first time the driver ran on QNX at all; its `VERIFY IN QNX 8.0` markers
are in `qnx/armdrv` and are not mine to change.

What it does not show, and the honest part: the round trip (median 44.5 ms, QEMU under TCG) is
longer than the driver's own link timeout (`WFS_ARM_LINK_TIMEOUT_MS`, 10 ms), so the driver flagged
`FAULT` on 99 of 200 states and `link_ok` was 0 at the end. The first successful run (an earlier
`armprobe` that did not print these figures) and the third ended with FAULT in the last state
(`flags 0x5`), the second without (`0x1`): the flag follows the age of the latest state, it is not an error in the
chain. That the 10 ms limit is only
exceeded because of TCG's speed is a guess: the x86_64 guest (KVM) was not run with the driver. No
timing here is a QNX or Cortex-A57 timing. `wfs-ctrl`, `wfs-safety` and the other processes were not
in this image, and the driver's ping (`WFS_ARM_DCMD_PING`) was never sent, so its brake path was
not exercised.

## What remains

* The standard aarch64le image still cannot be built because `devb-virtio` is not in the SDP. The
  RAM image works around it for the plant. A disk driver the SDP does have (`devb-nvme` or
  `devb-ahci`, with the matching QEMU device) would let the standard image boot; not tried.
  Networking in the RAM image uses a fixed address and the four prerequisites above, and is not part
  of `tools/mkimage.sh`.
* `wfs-plant` and `wfs-armdrv` ran together only in the aarch64le RAM image, 200 commands, on
  QEMU's TCG. Not done: the same in the x86_64 guest (KVM, to see whether the driver's 10 ms link
  limit holds when the emulation is fast), an image that also holds `wfs-ctrl` and `wfs-safety`,
  and the driver's ping and brake path.
* Frames (needs a renderer that works without GL, or a software GL, neither tried) and the
  wall-clock `--realtime` mode (so the plant can run at 1 kHz on its own clock, without the
  controller stepping it).
* Grasp contact: two picks (the gear and the vial) are compared on three platforms, twice each. Not
  tested: round objects lying on their side, fragile or slipping ones, and a pick planned by
  `qnx/plan/` instead of this joint-space test sequence. Not established: why the pad loses three
  of its four contact points before each torque step (see "What the torque steps are").
* The pose message is defined here in `plant/pose_msg.h`. If `wfs-ctrl` or the referee will use it,
  its type code (`WFS_MSG_BASE + 0x44`) and records would have to move into `qnx/common/ipc.h`,
  which is protected: a decision for its owner.
* Put the library (7 MB), `mjtest` and `wfs-plant` into the QNX image through `tools/mkimage.sh`, so
  the guest does not need `curl` and a 128 MB `/data` disk. Not done here: that file is outside this
  lane.
* Tell upstream: patches 0001 to 0003 are small and guarded, and could be offered to
  `google-deepmind/mujoco` as they are.

## Licence

MuJoCo is Apache-2.0; `LICENSE.mujoco` is the licence file of the 4.1.0 tag, unchanged. That tag
has no `NOTICE` file (checked with `git ls-tree`), so there is nothing further to carry. The patches and `build.sh`, `qnx-toolchain.cmake`,
`mjtest.c`, `mjref.py`, `make_bundle.sh`, `ram_image_aarch64le.sh`, `plant/plant.c`, `plant/pose_msg.h`, `plant/armprobe.c`, `plant/plantcheck.py` and `plant/test_plantcheck.py` are WorldFS code under this repository's MIT licence. The
dependency licences are in the table above.
