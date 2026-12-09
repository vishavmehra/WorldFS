# QNX 8.0 in QEMU: bring-up record

| Field | Value |
| --- | --- |
| Document | `results/qnx/qemu_bringup.md` |
| Lane | L20 (QEMU bring-up), branch `lane/L20` |
| Written | 2026-12-09 |
| Tooling | `tools/mkimage.sh`, `tools/run_demo.sh`, `tools/wfs-start.sh`, `tools/wfs.conf`, `tools/qemu_console.py`, `tools/qnx_smoke.c` |
| Make targets | `make image`, `make run`, `make demo` (`ARCH=x86_64` default, `ARCH=aarch64le`) |

**Read this first.** Every time and every number below is *measured in QEMU on this laptop*, with
other build lanes running on the same machine. None of it is a QNX guarantee, a real-time figure
or a certification claim. QEMU is not the target board.

## 1. Status in one table

| Item | State | Evidence |
| --- | --- | --- |
| Stock QNX 8.0 x86_64 image boots headless in QEMU with KVM, serial console | Done | section 3 |
| Shell prompt reached, time measured | Done | section 4 |
| Guest to host TCP (WSL and Windows) | Done | section 5 |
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
sh tools/run_demo.sh --arch x86_64             # boot on this terminal; leave with ctrl-a x
sh tools/run_demo.sh --arch x86_64 --headless  # boot in the background
sh tools/run_demo.sh --arch x86_64 --console --cmd 'uname -a'   # type into it, print the reply
sh tools/run_demo.sh --arch x86_64 --stop      # stop only the QEMU this script started
make image run ARCH=x86_64                     # the same through make
```

Images are built in `$HOME/qemu-wfs/wfs-<arch>/` (about 173 MB each), never in the repository.
`run_demo.sh --stop` signals a process only when its pid file names it *and* its command line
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

QEMU side (`tools/run_demo.sh`): `-netdev user,id=net0 -device virtio-net-pci,...` (user-mode
networking; no root and no bridge). The SDP's own `runimage` uses a bridge netdev, which needs
root set-up on the host, so `run_demo.sh` starts QEMU itself and copies the device lines from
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
4. **Windows to guest and UDP are not tested.** QEMU user networking lets the guest start flows.
   A Windows program that sends to the guest first (or that must answer a UDP datagram to a fixed
   port other than the sender's) needs a forward. `run_demo.sh` accepts one:
   `WFS_HOSTFWD=udp:127.0.0.1:47002-:47002 sh tools/run_demo.sh --headless` (QEMU `hostfwd`
   syntax). Whether the plant's UDP replies need it depends on the protocol that lane L8 and the
   plant lane settle. Open question; no measurement was made.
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
| `system_files.custom` | `/system/bin/wfs-<name>` (the nine processes, when built), `wfs`, `pack.sh`, `wfs-start`, `qnx_smoke` |
| `data_files.custom` | `/data/wfs/class_properties.csv`, `rules.demo`, `orders.csv`, `wfs.conf`, `tests/*`, `data/class_properties.csv` |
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
| 5 | `wfs-eyes` | (none) | `--host 10.0.2.2` |
| 6 | `wfs-referee` | `/dev/name/local/wfs/referee` | `--rules /data/wfs/rules.demo` |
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
WFS_QEMU_AARCH64=... sh tools/run_demo.sh --arch aarch64le --headless
WFS_QEMU_AARCH64=... sh tools/run_demo.sh --arch aarch64le --console --cmd 'uname -a' --cmd 'qnx_smoke'
```

(The command-line client also has `-myqnx.user` and `-myqnx.password`; typing a password on a
command line is a poor idea, so use the GUI.) After it boots, add the result under this heading.
Until then **there is no aarch64le boot transcript, no aarch64le boot time and no aarch64le hello
output in this document, because none exists.**

What is prepared and untested for the boot: `run_demo.sh --arch aarch64le` builds the QEMU command
line from `OPT_AARCH64_VERSION` in `local/options` (`8` gives `virt-4.2` with `cortex-a57`, `8.2`
gives `virt-7.2` with `cortex-a76`, `9` gives `virt-8.2` with `cortex-a710`; the presets are from
the `--aarch64-version` text of `mkqnximage --help`), virtio-mmio devices (`virtio-blk-device`,
`virtio-net-device`, `virtio-rng-device`) and **no KVM**, because the host CPU is x86. It will
therefore be slower than the x86_64 image. `// VERIFY IN QNX 8.0:` marker in `run_demo.sh`: the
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
`run_demo.sh --stop`), the WSL `http.server` listeners (by pid) and the Windows `http.server`
listeners on 8895 and 8899 (by pid, after checking their command lines). Processes of other lanes
were left alone.
