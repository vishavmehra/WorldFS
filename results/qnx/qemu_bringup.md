# QNX 8.0 in QEMU: bring-up record

Note: script, target and file names in this record are the names after the 2026-12-11 wording pass; the measured results are as captured.

| Field | Value |
| --- | --- |
| Document | `results/qnx/qemu_bringup.md` |
| Lane | L20 (QEMU bring-up), branch `lane/L20` |
| Written | 2026-12-09 |
| Tooling | `tools/mkimage.sh`, `tools/run_all.sh`, `tools/wfs-start.sh`, `tools/wfs.conf`, `tools/qemu_console.py`, `tools/qnx_smoke.c` |
| Make targets | `make image`, `make run`, `make start` (`ARCH=x86_64` default, `ARCH=aarch64le`) |

**Read this first.** Every time and every number below is *measured in QEMU on this laptop*, with
other build lanes running on the same machine. None of it is a QNX guarantee, a real-time figure
or a certification claim. QEMU is not the target board.

## 1. Status in one table

| Item | State | Evidence |
| --- | --- | --- |
| Stock QNX 8.0 x86_64 image boots headless in QEMU with KVM, serial console | Done | section 3 |
| Shell prompt reached, time measured | Done | section 4 |
| Guest to host TCP (WSL and Windows) | Done | section 5 |
| Guest to the real plant on Windows: UDP command and state, TCP frame header | Done, with a forward for the replies | section 12 |
| Our files, data and a start script inside the image | Done | section 6 |
| `hello` built with `qcc -Vgcc_ntox86_64` runs in the guest | Done | section 6 |
| Four of our host unit tests, built for QNX, pass in the guest | Done | section 7 |
| The nine `wfs-*` processes run in the guest | **Not done.** None of them compiles for QNX yet (lane L8). The start script skips a missing binary and says so | section 8 |
| aarch64le image boots | **Not done.** It cannot be built until a package is installed by a signed-in user | section 10 |
| Raspberry Pi 5 board | Not touched. No board | section 10.4 |

## 2. How to reproduce

All commands run inside WSL2 (distribution `Ubuntu-24.04`), from the repository root. The SDP
environment script is sourced by `mkimage.sh` itself. Nothing is built inside the repository
except `build/`.

```sh
sh tools/mkimage.sh --arch x86_64 --no-build   # stage files, build the image (about 90 s)
sh tools/mkimage.sh --arch x86_64              # same, but run `make -k all` for QNX first (see 8)
sh tools/run_all.sh --arch x86_64             # boot on this terminal; leave with ctrl-a x
sh tools/run_all.sh --arch x86_64 --headless  # boot in the background
sh tools/run_all.sh --arch x86_64 --console --cmd 'uname -a'   # type into it, print the reply
sh tools/run_all.sh --arch x86_64 --stop      # stop only the QEMU this script started
make image run ARCH=x86_64                     # the same through make
```

Images are built in `$HOME/qemu-wfs/wfs-<arch>/` (about 173 MB each), never in the repository.
`run_all.sh --stop` signals a process only when its pid file names it *and* its command line
contains this image's `ifs.bin` path, so no other QEMU on the machine is ever touched.

How the SDP was driven (no flag was guessed; each is from `mkqnximage --help`):
`--type=qemu --arch=x86_64 --ssh-ident=none --noprompt --hostname=worldfs --ram=1G --cpu=2
--users=root --build`. `--ssh-ident=none` because there is no key to install. `--users=root` so
the image has no extra accounts. 1 GB of guest RAM and 2 CPUs keep QEMU well under the 2 GB limit.

## 3. Stock image boot transcript (x86_64, KVM, headless)

The first image was built with no additions. Transcript of a boot (serial log, shortened):

```
non UEFI or UEFI+CSM boot
---> Starting slogger2
---> Starting PCI Services
---> Starting fsevmgr
---> Starting devb
---> Mounting file systems
Path=0 - Intel 82371SB   target=0 lun=0  Direct-Access(0) - QEMU HARDDISK
---> Starting Networking
---> Starting sshd
---> Starting misc
Process count:22

# uname -a
QNX noname 8.0.0 2026/10/30-09:10:05EDT x86pc x86_64
# pidin -F "%a %n" | head -n 14
     pid name
       1 /proc/boot/procnto-smp-instr
   16387 proc/boot/slogger2
   28676 proc/boot/pci-server
   49157 proc/boot/devc-ser8250
   57351 proc/boot/ksh
   61446 proc/boot/fsevmgr
   65544 proc/boot/devb-eide
  131081 system/bin/random
  143370 system/bin/pipe
  155659 system/bin/devc-pty
  159756 system/bin/dumper
  163853 system/bin/io-sock
  225297 system/bin/dhcpcd
# pidin arg | wc -l
20
TIMING (measured, QEMU on this laptop, not a QNX guarantee): first_console_byte=12.77s shell_prompt=14.37s startup_done=19.40s
```

The console is a root shell with prompt `# ` and no login (from `output/build/startup.sh`: the
console runs `on -d -t /dev/ser1 ksh -l`). QEMU runs with `-daemonize -pidfile`, the serial port is
a unix socket (`ser0.sock`) and everything the guest prints is also written to `serial.log`.

Boot timing was read from `serial.log` and not from the socket, because the socket drops what it
prints while no client is connected. `t0` is written just before QEMU starts.

## 4. Boot time, measured

Time is counted from the moment before QEMU is launched. Three marks: first byte on the serial
console, the `# ` shell prompt, and the `Process count:N` line that ends `post_startup.sh`.

| Run | Image | first console byte | shell prompt | startup done | Note |
| --- | --- | --- | --- | --- | --- |
| 1 | WFS (before the network wait) | 3.57 s | 7.33 s | 11.61 s | |
| 2 | WFS | 2.29 s | 11.36 s | 26.77 s | host busy with other lanes' builds |
| 3 | WFS | 0.39 s | 3.46 s | 13.76 s | |
| 4 | WFS | 1.63 s | 3.06 s | 14.57 s | |
| 5 | WFS | 1.03 s | 3.70 s | 12.26 s | |
| 6 | WFS | 2.01 s | 5.20 s | 14.88 s | |
| 7 | WFS (final script) | 0.52 s | 3.79 s | 16.59 s | address after 7 s |
| 8 | stock, first boot after a long idle | 12.77 s | 14.37 s | 19.40 s | cause of the slow start not investigated |

Reading it honestly: on the WFS image the shell prompt took 3.06 s to 11.36 s over seven boots (five
of the seven at or under 5.2 s). The `startup done` mark is later because `wfs-start` waits for the
network address (section 5): it printed "vtnet0 has an address after 4 s to 7 s" in the
runs that had it. The spread is large because the laptop was shared. Do not quote one run as "the
boot time".

## 5. Networking

### 5.1 Which network stack the image uses (from the image itself)

`output/build/startup.sh`, generated by `mkqnximage --type=qemu --arch=x86_64`:

| Part | What it starts |
| --- | --- |
| Stack | `io-sock -m phy -m pci -m usb -d vtnet_pci` (the QNX 8.0 `io-sock` stack; not `io-pkt`) |
| Driver | `vtnet_pci`, the virtio network device. Interface name in the guest: `vtnet0` |
| Address | `dhcpcd -bq`. It runs in the background, so the address arrives **a few seconds after the prompt** |
| Remote access | `sshd` and `qconn` are started by the stock image (no key is installed) |

QEMU side (`tools/run_all.sh`): `-netdev user,id=net0 -device virtio-net-pci,...` (user-mode
networking; no root and no bridge). The SDP's own `runimage` uses a bridge netdev, which needs
root set-up on the host, so `run_all.sh` starts QEMU itself and copies the device lines from
`runimage`. The guest gets `10.0.2.15/24` from QEMU's DHCP. The machine QEMU runs on is `10.0.2.2`.

```
# ifconfig vtnet0 | grep inet
        inet6 fe80::5054:ff:fe65:38f8%vtnet0 prefixlen 64 scopeid 0x5
        inet 10.0.2.15 netmask 0xffffff00 broadcast 10.0.2.255
```

### 5.2 Where the plant and the coprocessor run

The plant (MuJoCo) and the coprocessor run on **Windows**. QEMU runs inside **WSL2**. So "the host"
means two different machines, and the guest reaches them differently:

| Target | Address from the guest | Why |
| --- | --- | --- |
| A program inside WSL | `10.0.2.2` | QEMU user networking maps it to the WSL machine's own loopback |
| A program on Windows | the WSL default gateway, `192.168.208.1` at the time of writing | WSL2 NAT mode: Windows is the gateway of the WSL virtual network |

The gateway address **changes at every WSL boot**. Scripts must read it with
`ip route | awk '/default/ {print $3}'` and never hard-code it.

### 5.3 Proof: TCP from the guest, on the final image

`qnx_smoke HOST PORT` is our own program (`tools/qnx_smoke.c`): a non-blocking `connect()` with a
5 s timeout. Listeners were started by this lane and stopped afterwards.

| From the guest | Listener | Result |
| --- | --- | --- |
| `qnx_smoke 10.0.2.2 8898` | `python3 -m http.server 8898 --bind 127.0.0.1` in WSL | `CONNECTED in 2.1 ms` |
| `qnx_smoke 192.168.208.1 8899` | `python -m http.server 8899 --bind 0.0.0.0` on Windows | `CONNECTED in 2.0 ms` (another run: `11.7 ms`) |
| `qnx_smoke 10.0.2.2 8897` | nothing | `FAILED: Connection refused (1.0 ms)` |
| `qnx_smoke 192.168.208.1 8895` | Windows python bound to `127.0.0.1` only | `TIMEOUT after 5 s` |
| `curl -s -m 5 http://10.0.2.2:8898/hello.txt` | the WSL listener | printed `hello from the WSL host listener` |
| `curl -s -m 5 http://192.168.208.1:8899/hello.txt` | the Windows listener | printed `hello from the windows host listener` |

The WSL listener's own log shows the guest's request (`GET /hello.txt HTTP/1.1" 200`), so the
connection really reached it.

### 5.4 What was found, and what is left open

1. **A Windows service must listen on `0.0.0.0`.** One bound to `127.0.0.1` is not reachable from
   the guest (row 4 above: a 5 s timeout, not a refusal).
2. **Windows Defender Firewall.** Explicit inbound *Block* rules for `python.exe` exist on the
   Public profile of this laptop. The guest connection worked anyway with a `0.0.0.0` listener, so
   the WSL virtual adapter is evidently not on the Public profile (which profile it is on was not
   checked). If a different Python or profile is blocked, the symptom is the 5 s `TIMEOUT`.
   Nothing in the firewall was changed by this lane.
3. **Mirrored networking** (`networkingMode=mirrored` in `%UserProfile%\.wslconfig`) would remove
   the gateway lookup. It needs `wsl --shutdown`, which would kill other lanes' WSL sessions, so it
   was **not tried**. Not verified here.
4. **UDP replies need a forward.** The plant answers to the sender's address at the fixed port
   47002, which the NAT does not map back. Measured (section 12.2): 0 of 20 replies without the
   forward, all with `WFS_HOSTFWD=udp::47002-:47002`, which `run_all.sh` now sets by default.
   Windows to guest in general (a Windows program that starts a conversation) is still not tested.
5. **DHCP lag.** Right after the prompt the guest has no route: the first test run printed
   `Network is unreachable`. `wfs-start` now waits up to `WFS_NET_WAIT_S` (20 s) for an IPv4
   address on `WFS_NET_IF` (`vtnet0`) before it starts anything that talks to the host. Measured:
   4 to 7 s.

## 6. Putting our files in the image

`mkqnximage` reads extra content from `<image dir>/local/snippets/<group>.custom` (verified in the
SDP's `mkqnximage/inputs/*.custom` headers). Each line is the `mkifs` form
`[uid=0 gid=0 perms=0555] dest=source`, with `dest` relative to the partition root. Absolute source
paths work; **spaces in a path break the syntax**, so `mkimage.sh` first copies everything into a
space-free staging directory (`$HOME/qemu-wfs/wfs-<arch>-stage`; the repository path has a space).

| Snippet | Content |
| --- | --- |
| `system_files.custom` | `/system/bin/wfs-<name>` (the nine processes, when built), `wfs`, `pack.sh`, `wfs-start`, `qnx_smoke`, `plant_probe` |
| `data_files.custom` | `/data/wfs/class_properties.csv`, `site.rules`, `orders.csv`, `wfs.conf`, `tests/*`, `data/class_properties.csv` |
| `post_start.custom` | the single line `wfs-start` (run at the end of `post_startup.sh`) |

`/system` and `/data` are writable partitions of the image. `PATH` is `/proc/boot:/system/bin`.

Proof, on the final image:

```
# ls -l /system/bin/wfs* /system/bin/pack.sh /system/bin/qnx_smoke
-r-xr-xr-x  1 root root  2220 2026-12-09 13:45 /system/bin/pack.sh
-r-xr-xr-x  1 root root 14120 2026-12-09 13:45 /system/bin/qnx_smoke
-r-xr-xr-x  1 root root 10610 2026-12-09 13:45 /system/bin/wfs
-r-xr-xr-x  1 root root  3518 2026-12-09 13:45 /system/bin/wfs-start
# qnx_smoke
hello from QNX 8.0.0 worldfs, machine x86pc
monotonic clock 25.731 s
```

The hello program is built with `qcc -Vgcc_ntox86_64 -std=c11 -D_POSIX_C_SOURCE=200809L -Wall
-Wextra -Werror -O2 ... -lsocket`. Two qcc facts verified while building it (both matter to lane L8):

* Plain `-std=c11` hides `clock_gettime` and `CLOCK_MONOTONIC`; `-D_POSIX_C_SOURCE=200809L` (or
  `-std=gnu11`) brings them back.
* Socket calls need `-lsocket` (undefined references without it).

## 7. Our own code running in the guest

The nine `wfs-*` processes do not compile yet, so four pure-logic host unit tests are built for
the target instead (`WFS_GUEST_TESTS` in `mkimage.sh`) and run in the guest from `/data/wfs`.
`test_mass_prior` reads `data/class_properties.csv` relative to its working directory, which is why
the data file is also installed at `/data/wfs/data/`.

```
# cd /data/wfs; for t in /data/wfs/tests/*; do $t > /tmp/o.txt 2>&1; echo "$t rc=$?"; tail -n 1 /tmp/o.txt; done
/data/wfs/tests/test_kin_fk rc=0            test_kin_fk.c: 9410 checks, 0 failed
/data/wfs/tests/test_mass_prior rc=0        test_mass_prior.c: 478 checks, 0 failed
/data/wfs/tests/test_math3d_basic rc=0      test_math3d_basic.c: 5449 checks, 0 failed
/data/wfs/tests/test_referee_errmap rc=0    test_referee_errmap.c: 213 checks, 0 failed
```

(Paths in the check lines shortened; the guest prints the full build path.) This shows that
`qnx/plan/kin.c`, `qnx/common/math3d.c`, `qnx/scene/mass.c` and the referee error map compile for
QNX 8.0 and behave the same there. It says nothing about the processes themselves.

An exploratory compile of all 116 `tests/unit/test_*.c` files with `qcc -Vgcc_ntox86_64`
(`-std=gnu11 -D_POSIX_C_SOURCE=200809L -Werror`) built 89 and failed 27. The failures were not
analysed here; they are lane L8's to read. This was a probe, not a run of those tests.

## 8. The start script and what lane L8 must produce

`tools/wfs-start.sh` is installed as `/system/bin/wfs-start` and runs at the end of boot. Order
from `docs/technical-doc.md` section 7.3. For each process it runs `wfs-NAME $WFS_ARGS_NAME`
in the background, with output appended to `/data/wfs/log/wfs-NAME.log`, optionally waits for a
ready path, then checks the process is alive with `kill -0`. A binary that is not in the image is
skipped with a message; a process that dies is reported as failed.

| Step | Binary | Ready when this path exists | Arguments (edit in `/data/wfs/wfs.conf`, source `tools/wfs.conf`) |
| --- | --- | --- | --- |
| 1 | `wfs-armdrv` | `/dev/arm0` | none |
| 2 | `wfs-safety` | `/dev/name/local/wfs/safety` | none |
| 3 | `wfs-ctrl` | `/dev/name/local/wfs/ctrl` | none |
| 4 | `wfs-scene` | `/dev/name/local/wfs/scene` | `--classes /data/wfs/class_properties.csv` |
| 5 | `wfs-eyes` | (none) | `--host $WFS_HOST_IP` (the Windows gateway under WSL2, set by `mkimage.sh`) |
| 6 | `wfs-referee` | `/dev/name/local/wfs/referee` | `--rules /data/wfs/site.rules` |
| 7 | `wfs-plan` | `/dev/name/local/wfs/plan` | none |
| 8 | `wfs-tree` | `/world` | none |
| optional | `wfs-ask` | only when `WFS_START_ASK=yes` | none |

The ready paths use the names from `qnx/common/ipc.h` (`WFS_NAME_*`) under `/dev/name/local/`.
`// VERIFY IN QNX 8.0:` marker in `wfs-start.sh`: that `name_attach()` in this SDP shows up under
`/dev/name/local/`. It has not been exercised, because no process runs yet. The argument lists
were taken from each `main.c` usage text and from the draft glue; L8 owns them and may change the
file.

**What L8 must deliver so that `tools/mkimage.sh` picks it up:**

1. `make all QCC=qcc QTARGET=gcc_ntox86_64` (and `gcc_ntoaarch64le`) writes `build/wfs-armdrv
   build/wfs-safety build/wfs-ctrl build/wfs-scene build/wfs-eyes build/wfs-referee build/wfs-plan
   build/wfs-tree build/wfs-ask` and optionally `build/wfs`. `mkimage.sh` copies them to
   `build/<arch>/` and checks with `file` that each one is an ELF of the requested architecture.
2. Compile flags: `-D_POSIX_C_SOURCE=200809L` or `-std=gnu11` (the current `-std=c11` hides the
   POSIX clock names), and `-lsocket` wherever sockets are used (`wfs-eyes`).
3. State seen on 2026-12-09 with `make -k all` (about 220 s over `/mnt/d`): 0 of 9 build.
   Missing `main` in armdrv, safety and ask; undefined `sanitize_*` in scene; undefined
   `kin_compute_frames` in eyes. `mkimage.sh` builds an image anyway and prints
   `WARNING 0 of 9 wfs-* binaries built`; `--require-all` (`make image STRICT=1`) makes that fatal.
4. Process names registered with `name_attach()` as in `ipc.h`; `/dev/arm0` and `/world` served by
   the resource managers. If a name or path differs, change the ready path in `wfs-start.sh`.

## 9. Things that did not work (kept for the next person)

| What | Cause | Fix |
| --- | --- | --- |
| QEMU died when the WSL session ended (`terminating on signal 1`) | it was a child of the session | `-daemonize -pidfile` |
| `sh tools/mkimage.sh` exited 2 with no output | sourcing the SDP environment script in `dash` aborts the shell | re-exec under `bash` |
| `mkqnximage` "could not set the options" | the stage directory inside the image directory made it non-empty | stage next to it: `<dir>-stage` |
| Console missed the start of the boot | the socket drops output until a client connects | read boot text and timing from `serial.log` |
| `qnx_smoke` would not compile | `-std=c11` hides POSIX names; sockets need a library | `-D_POSIX_C_SOURCE=200809L`, `-lsocket` |
| `Network is unreachable` right after the prompt | `dhcpcd -bq` is asynchronous | `wfs-start` waits for the address |
| One early WSL-to-Windows `curl` timed out (exit 28) | not reproduced; cause unknown | none |

## 10. aarch64le (stands in for Pi 5 CPU arch; not hardware)

This section is about the *CPU architecture* only. It is **not a Raspberry Pi** and nothing here
runs on one. The Pi 5 has an aarch64 CPU, so an aarch64le image in QEMU is the closest check that
can be done without the board. The check is incomplete: see 10.2.

### 10.1 What was checked

| Question | Answer | How |
| --- | --- | --- |
| Does `mkqnximage` support `--arch=aarch64le` for QEMU? | Yes | `mkqnximage --help` lists `--arch=[x86_64\|aarch64le]`; the QEMU snippets contain `#define __STARTUP__ startup-qemu-virt` |
| Is `qemu-system-aarch64` installed in WSL? | **No** (`which` printed nothing) | |
| Can it be had without root? | Yes. `sudo` needs a password, so nothing was installed system-wide. `apt-get download qemu-system-arm` fetched one package and `dpkg-deb -x` unpacked it into `~/qemu-wfs/qemu-arm-root` | download **10,958,994 bytes (11.0 MB)**, 58 MB unpacked; QEMU 8.2.2 |
| Does that QEMU accept our machine and device set? | Yes | `-machine virt-4.2 -cpu cortex-a57 ... virtio-net-device ... virtio-rng-device` started and ran until a 5 s timeout killed it. No kernel was loaded, so this proves option acceptance only |
| Do our programs build for aarch64le? | Yes | `file` below |

`file` on the staged binaries built with `qcc -Vgcc_ntoaarch64le` (same flags as for x86_64):

```
bin/qnx_smoke:             ELF 64-bit LSB pie executable, ARM aarch64, ... interpreter /usr/lib/ldqnx-64.so.2
tests/test_kin_fk:         ELF 64-bit LSB pie executable, ARM aarch64, ... interpreter /usr/lib/ldqnx-64.so.2
tests/test_mass_prior:     ELF 64-bit LSB pie executable, ARM aarch64, ...
tests/test_math3d_basic:   ELF 64-bit LSB pie executable, ARM aarch64, ...
tests/test_referee_errmap: ELF 64-bit LSB pie executable, ARM aarch64, ...
```

(`qnx_smoke` is the hello program; the others are the same unit tests as in section 7. No
`wfs-*` process builds yet, so there is no process binary to show for either architecture.)

### 10.2 Why it was not booted (blocked, needs the user)

`sh tools/mkimage.sh --arch aarch64le` stops at the image step:

```
output/build/ifs.build:23 Host file 'startup-qemu-virt' not available
Failed to create ifs boot image
mkimage: HINT startup-qemu-virt is not installed. Install the SDP package
mkimage:      com.qnx.qnx800.target.qemuvirt (about 138 KB) in QNX Software Center, signed in, ...
```

The SDP has no aarch64 startup program for QEMU: `find ~/qnx800 -name 'startup-*'` finds only
`startup-apic` and `startup-x86` (x86_64). The missing file is in the package below. Installing it
with the command-line Software Center failed because the server wants a signed-in myQNX user:

```
UnauthorizedException: Request requires authorization:
  /swcenter/api/1/packages/com.qnx.qnx800.target.qemuvirt/0.2.1.00087T202507241124L/download
(exit code 13; the installed package count was 231 before and after, so nothing changed)
```

Per the lane rules no credentials were entered and no licence was accepted.

**What the user has to do (one step):** in QNX Software Center, signed in, install
`com.qnx.qnx800.target.qemuvirt` (version `0.2.1.00087T202507241124L`, download **137,792 bytes**).
Then:

```sh
WFS_QEMU_AARCH64=$HOME/qemu-wfs/qemu-arm-root/usr/bin/qemu-system-aarch64 \
  sh tools/mkimage.sh --arch aarch64le --no-build
WFS_QEMU_AARCH64=... sh tools/run_all.sh --arch aarch64le --headless
WFS_QEMU_AARCH64=... sh tools/run_all.sh --arch aarch64le --console --cmd 'uname -a' --cmd 'qnx_smoke'
```

(The command-line client also has `-myqnx.user` and `-myqnx.password`; typing a password on a
command line is a poor idea, so use the GUI.) After it boots, add the result under this heading.
Until then **there is no aarch64le boot transcript, no aarch64le boot time and no aarch64le hello
output in this document, because none exists.**

What is prepared and untested for the boot: `run_all.sh --arch aarch64le` builds the QEMU command
line from `OPT_AARCH64_VERSION` in `local/options` (`8` gives `virt-4.2` with `cortex-a57`, `8.2`
gives `virt-7.2` with `cortex-a76`, `9` gives `virt-8.2` with `cortex-a710`; the presets are from
the `--aarch64-version` text of `mkqnximage --help`), virtio-mmio devices (`virtio-blk-device`,
`virtio-net-device`, `virtio-rng-device`) and **no KVM**, because the host CPU is x86. It will
therefore be slower than the x86_64 image. `// VERIFY IN QNX 8.0:` marker in `run_all.sh`: the
device lines were copied from `runimage` and the generated `startup.sh` is expected to start
`io-sock ... -m fdt -d vtnet_mmio`; neither could be checked without the image.

### 10.3 Raspberry Pi board support packages for QNX 8.0 (listed, not downloaded)

Names from `qnxsoftwarecenter_clt -offline -list` and `-listAccessible` (the local package list).
Sizes from the properties `download.size` and `artifact.size` in the Software Center's local
metadata cache (`artifacts.xml`); that was a read of a local file, and nothing was downloaded.
Latest versions at the time of writing:

| Board | Package name | Version | Download | Installed | Accessible with this licence |
| --- | --- | --- | --- | --- | --- |
| Raspberry Pi 5 | `com.qnx.qnx800.bsp.hw.raspberrypi_bcm2712_rpi5` | `0.5.0.00738T202610301506L` | **25,550,700 bytes** | 102,202,800 bytes | listed as accessible |
| Raspberry Pi 4 | `com.qnx.qnx800.bsp.hw.raspberrypi_bcm2711_rpi4` | `0.4.0.00837T202610301505L` | **22,903,208 bytes** | 91,612,832 bytes | listed as accessible |

Related packages listed: `com.qnx.qnx800.quickstart.rpi5`, `com.qnx.qnx800.quickstart.rpi4` (QNX
quick start images), `com.qnx.qnx800.target.driver.cypress_dhd_sdio_rpi5_2_11` (Wi-Fi driver).
Nothing from this table was downloaded. Both are under the 50 MB limit, but downloads from the
same server asked for a myQNX sign-in (10.2), so they would fail for the same reason.

### 10.4 What a Pi 5 image would still need (from `mkqnximage` and a probe; not done)

`mkqnximage --extra-dirs=rasppi --type=rasppi5 --part-sizes=<boot>:<system>[:<data>]
--repos=<firmware directory>:...` is the form the help text gives. A probe run in an empty
directory (`~/qemu-wfs/rpi5-probe`) showed it needs the BSP package above and the Raspberry Pi
firmware files (device tree and overlays), which are not part of the SDP. No SD card image was
produced and no board was touched. Whether the whole system runs on the board is therefore
**unknown**.

## 11. Cleanup performed

Every process this lane started was stopped: the QEMU instances (by pid file via
`run_all.sh --stop`), the WSL `http.server` listeners (by pid) and the Windows `http.server`
listeners on 8895 and 8899 (by pid, after checking their command lines). The two plants on Windows
(lock-step and real-time, with the render process) and the scratch echo listener of section 12 were
stopped by pid after reading their command lines; another lane's plant on other ports was left alone.
Processes of other lanes were left alone.

## 12. Guest to plant link (UDP command and state, TCP frame header)

The link that `wfs-armdrv`'s simulated back end and `wfs-eyes` will use, proved with the **real plant**
(`host/plant/plant.py`, MuJoCo, on Windows) and a small guest client, `tools/plant_probe.c`
(installed as `/system/bin/plant_probe`). All times are *measured in QEMU on this laptop* while
other lanes were building and running their own plants: nothing here is a real-time figure, and
the shape of the numbers matters more than any one of them.

### 12.1 What was run

| Part | How |
| --- | --- |
| Plant | `python host/plant/plant.py --scene data/warehouse_scene.xml --lockstep --bind 192.168.208.1` (and the same with `--realtime`), the repository's venv Python, started from the lane worktree. `WFS_ARM_MODEL_DIR` pointed at the arm model of the main checkout, because a worktree has no `models/` folder (`make models` is the normal way). No `-I` flag: isolated mode drops the script folder from the import path and `import bridges` fails |
| Bind address | The plant listens on the Windows address of the WSL virtual adapter (`192.168.208.1`, the guest's gateway), not on `0.0.0.0`, so only machines on the WSL network can reach it. Both the UDP port 47001 and the TCP port 47003 bound there and worked. The firewall was not changed |
| Mode used for the walkthrough | `--realtime` is the mode the walkthrough uses (`WFS_PLANT_REALTIME` defaults to `1` in `docs/env.template.md`); `--lockstep` is what the tests use. Both were measured |
| Wire format | Not retyped: the client includes `qnx/common/ipc.h` and `config.h`. `wfs_arm_cmd_t` is 88 bytes (`'<HHIII9d'`), `wfs_arm_state_t` 192 bytes (`'<HHIII22d'`), `wfs_frame_hdr_t` 104 bytes (`'<IHHHHIQII4f7d'`), pinned by `_Static_assert` in `ipc.h` and by `host/plant/bridges.py`. The draft back end sends and receives the structs as they are (`git show draft/qnx-unverified:qnx/armdrv/sim_backend.c`), and so does the client |
| Command | `ArmCmd` "hold at HOME": position mode, `val` = `WFS_ARM_PARK_Q` (the plant's HOME_Q), gripper `WFS_ARM_GRIP_MAX_M` and `WFS_ARM_GRIP_FORCE_N`, `req_id` = 1, 2, 3 ... The plant echoes `req_id` in the state of the tick that took the command |
| Round trip | From `sendto()` of command *k* to the arrival of the first state carrying `req_id` *k*, read from `CLOCK_MONOTONIC` in the guest. `clock_getres()` says 1 ms but the smallest step between two readings was 34 to 39 ns, so microsecond figures are usable |
| Host address | The guest addresses the plant at the Windows gateway. `mkimage.sh` now writes it into `/data/wfs/wfs.conf` as `WFS_HOST_IP` and `local/host_ip`, `wfs-start` also exports it as `WFS_HOST_ADDR` (the variable the draft `wfs-armdrv` reads), and `run_all.sh` warns when WSL has since changed address. The draft's default `10.0.2.2` would send commands to the WSL machine, not to Windows |

### 12.2 Do replies come back through QEMU's NAT without a forward? No

`ArmLink.send_state` replies to the **source address of the command at the fixed state port 47002**
(`host/plant/bridges.py`), not to the source port. Behind QEMU's user-mode NAT the command leaves
from a socket of the WSL machine with an ephemeral port, and nothing there listens on 47002.

| Run | Result |
| --- | --- |
| `WFS_HOSTFWD=` (no forwards; QEMU `-netdev user,id=net0`), lock-step plant, 20 commands | `sent 20, answered 0, lost 20`; no state arrived at all |
| Did the plant get those 20? | Yes. The next run, with the forward, started at plant tick **21** (lock-step: one tick per command), so the 20 commands arrived and only the replies were lost |
| Default forward `hostfwd=udp::47002-:47002` (confirmed in the QEMU command line) | every reply arrives, section 12.3 |

So `run_all.sh` now sets `WFS_HOSTFWD` to `udp::47002-:47002` unless the environment sets it (an
empty value means none; the port follows `WFS_PLANT_STATE_PORT`). Note that QEMU then listens on
that UDP port on every address of the WSL machine; the only thing that can reach it is a host on
the WSL virtual network, but state datagrams are not authenticated (the plant protocol has no
signature), so this is a walkthrough setting. Both explanations above (source address, ephemeral port)
are read from the plant code; the measured facts are the 0 of 20 and the tick number.

### 12.3 Round trip and loss

**Lock-step plant, ping-pong (the next command goes out when the reply arrives), forward on.**
Two runs of 2000 commands in the same boot:

| Run | Answered | Lost | min | median | mean | p99 | max |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 2000 of 2000 | 0 | 2032 us | **2889 us** | 3204 us | **9109 us** | 34650 us |
| 2 | 2000 of 2000 | 0 | 2016 us | **2890 us** | 3199 us | **8312 us** | 45188 us |

The plant ticks went 21..2020 and 2021..4020: exactly one tick per command, none missing from
the stream, no duplicates, no reordered datagram. In 4000 command and 4000 reply datagrams, none
was lost. The arm stayed on its park pose: largest `|q - WFS_ARM_PARK_Q|` in any state 0.0064 rad.

**Baseline without the physics.** A scratch listener on the same address, built from the plant's own
`ArmLink` and answering every command at once with an `ArmState` (not committed):

| Run | Answered | Lost | min | median | mean | p99 | max |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 2000 of 2000 | 0 | 809 us | **1212 us** | 1686 us | 11465 us | 17983 us |
| 2 | 2000 of 2000 | 0 | 769 us | **1225 us** | 1573 us | 11061 us | 20718 us |

So of the 2.9 ms median in lock-step, about 1.2 ms is the path (guest, NAT, Windows, forward, guest)
and about 1.7 ms is the plant's own step. The p99 is 8 to 11 ms with and without the physics, so those
stalls are mostly in the path and not in the plant. Both are *host-load* figures.

**Real-time plant** (`--realtime`, the walkthrough mode), forward on:

| Client | Runs | Answered | median | p99 | Stream of plant ticks |
| --- | --- | --- | --- | --- | --- |
| ping-pong, 1000 commands | 2 | 1000 of 1000, 1000 of 1000 | 3077 us, 3017 us | 26489 us, 16034 us | no tick missing |
| paced 200 Hz, 2000 commands | 1 | 1877 of 2000 | 3175 us | 15481 us | no tick missing |
| paced 100 Hz, 1000 commands | 1 | 960 of 1000 | 3546 us | 33412 us | no tick missing |
| paced 500 Hz, 2000 commands | 5 | 1381 to 1527 of 2000 | 2994 to 3264 us | 14463 to 21137 us in 4 runs; **439667 us** in 1 | no tick missing in 4 runs; **347 ticks missing** in the one with the 440 ms p99 |
| paced 1000 Hz, 5000 commands | 1 | 1734 of 5000 | 3446 us | 38448 us | no tick missing |

What this shows, and what it does not:

* The plant's state stream is intact: in 9 of 10 realtime runs, every plant tick number arrived, so
  no state datagram was lost. The tenth run had a stall of about half a second (p99 440 ms, max
  494 ms) in which 347 ticks never reached the guest. Cause not found; the laptop was busy.
* The real-time plant did **not** hold 1 kHz here: the guest saw **621 to 740 ticks per second**
  (the seven runs that printed a rate: 621, 650, 668, 673, 692, 697 and 740; 1 kHz is the design
  rate). The plant's loop is Python on a Windows laptop under load. If the 1 kHz figure matters
  for the walkthrough, that is a plant-lane item.
* Commands that were not echoed in the paced realtime runs (4 percent at 100 Hz, 6 at 200 Hz, 24 to 31
  at 500 Hz, 65 at 1000 Hz) are
  **not shown to be network loss**. The real-time plant drains the socket and applies only the newest
  command per tick, and echoes only that one's `req_id` (`run_realtime` in `plant.py`); when the loop
  stalls for a few milliseconds, older commands are superseded. Lock-step, where one command is one
  tick, delivered every command (the tick count above), and the ping-pong real-time runs lost none.
  What was not measured is the split between "superseded" and "lost" at high paced rates.

### 12.4 TCP frame header from the guest

`plant_probe -f 47003`, after the command run, against the real-time plant (frames are produced
while a TCP client is connected):

```
frame tcp 192.168.208.1:47003 connected in 18.1 ms, header (104 bytes) after 397 ms: magic ok, version 1,
  enc 0x5, 640x480, seq 23, t_ns 184267000000, jpeg 55127 B, depth 614400 B, fx 461.0
```

An earlier run, the first client of that plant process, had to wait **2347 ms** for the header
(connect 21.9 ms, seq 0): the first frame includes the renderer's start-up. `enc 0x5` is JPEG plus raw
16-bit depth, the combination `ipc.h` and `bridges.py` define, and `depth 614400` is 640 x 480 x 2.
Only the header was read; the JPEG and depth bytes after it were not checked. In lock-step mode the
plant renders a frame only when a command advances the clock, so a client that connects while no
commands flow gets no frame; that case was not run.

### 12.5 What `make start` needs from this

1. Start the plant on Windows with `--bind <the WSL gateway address>` and the arm model reachable
   (`make models`). The plant lane's own start script should pick the address the way
   `mkimage.sh` does (`ip route` inside WSL gives it; on Windows it is the address of the
   "vEthernet (WSL ...)" adapter).
2. Build the image with `mkimage.sh` **after** every WSL restart, or edit `WFS_HOST_IP` in
   `/data/wfs/wfs.conf`; `run_all.sh` prints a warning when they differ.
3. Leave `WFS_HOSTFWD` at its default so the plant's state reaches the guest.
4. `wfs-armdrv` must take the plant address from `WFS_HOST_ADDR` and the ports from
   `WFS_PLANT_CMD_PORT` / `WFS_PLANT_STATE_PORT` (as the draft does), and must bind the state port
   with `INADDR_ANY`, as `plant_probe` does; it worked in the guest without a policy rule. `wfs-eyes`
   gets the same address as `--host` from `wfs.conf`.
