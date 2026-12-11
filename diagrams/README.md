# WorldFS diagrams

Twenty architecture diagrams, drawn in draw.io. Each one is a `.drawio` source you can open and edit, and an `.svg` export that renders on GitHub. Every name, port, priority, message code and path in them comes from the files in this repository. None of them quotes a timing figure.

## Gallery

### 1. Overview

A file command on QNX becomes a safe, checked move of a simulated arm: the whole system on one page.

![Overview](01-overview.svg)

Source: [01-overview.drawio](01-overview.drawio)

### 2. Architecture

The nine QNX processes, the shared scene and the simulated world, with requests flowing down and perception flowing up.

![Architecture](02-architecture.svg)

Source: [02-architecture.drawio](02-architecture.drawio)

### 3. What happens when you type mv

A sequence diagram of one successful `mv`, from the shell to the camera's confirmation that releases the caller.

![mv sequence](03-mv-sequence.svg)

Source: [03-mv-sequence.drawio](03-mv-sequence.drawio)

### 4. What happens when a move is refused

The referee says no before anything is planned, the errno comes back, and the arm never moves.

![Refusal sequence](04-refusal-sequence.svg)

Source: [04-refusal-sequence.drawio](04-refusal-sequence.drawio)

### 5. The priority ladder

Every process's priority from `qnx/common/prio.h`, with the control loop and the safety monitor above everything else.

![Priority ladder](05-priority-ladder.svg)

Source: [05-priority-ladder.drawio](05-priority-ladder.drawio)

### 6. The resource manager

How `wfs-tree` claims the path `/world` and turns each file operation into a message to its peers.

![Resource manager](06-resource-manager.svg)

Source: [06-resource-manager.drawio](06-resource-manager.drawio)

### 7. The world tree

The layout of `/world`: places, objects, property files, views and the control files, and what `stat()` and the permission bits mean.

![World tree](07-world-tree.svg)

Source: [07-world-tree.drawio](07-world-tree.drawio)

### 8. The control loop

The seven steps of every tick in `wfs-ctrl`, its mailbox and shared buffers, and the rules that keep the loop free of anything slow.

![Control loop](08-control-loop.svg)

Source: [08-control-loop.drawio](08-control-loop.drawio)

### 9. The safety monitor

The ordered checks of one poll, the stop latch that starts set, and the two ways the arm is braked.

![Safety monitor](09-safety-monitor.svg)

Source: [09-safety-monitor.drawio](09-safety-monitor.drawio)

### 10. The arm driver

`wfs-armdrv` as the only door to the arm: its two callers, the limit check on every command, the watchdog and the back ends.

![Arm driver](10-arm-driver.svg)

Source: [10-arm-driver.drawio](10-arm-driver.drawio)

### 11. The fifteen referee checks

The fixed order of the checks that decide whether a move is allowed, which process runs each one, and the errno each failure returns.

![Referee checks](11-referee-checks.svg)

Source: [11-referee-checks.drawio](11-referee-checks.drawio)

### 12. The perception pipeline

From a camera frame to a name in the filesystem, with the vision models advising and the geometry deciding.

![Perception pipeline](12-perception-pipeline.svg)

Source: [12-perception-pipeline.drawio](12-perception-pipeline.drawio)

### 13. Shared memory

The seven shared-memory blocks, which process writes each one, and who may read it.

![Scene and shared memory](13-scene-shared-memory.svg)

Source: [13-scene-shared-memory.drawio](13-scene-shared-memory.drawio)

### 14. IPC and channels

Every message and pulse between the processes, the registered names and the shape of the wire format.

![IPC and channels](14-ipc-and-channels.svg)

Source: [14-ipc-and-channels.drawio](14-ipc-and-channels.drawio)

### 15. Security

The QNX 8.0 security policy: one type per process, who may open a channel to whom, and the one door to each resource.

![Security](15-security.svg)

Source: [15-security.drawio](15-security.drawio)

### 16. The host and the QEMU network

Which program talks over which port between the laptop and the QNX guest, and why one port is forwarded.

![Host and QEMU network](16-host-and-qemu-network.svg)

Source: [16-host-and-qemu-network.drawio](16-host-and-qemu-network.drawio)

### 17. Boot sequence

How `wfs-start` brings the processes up in a fixed order so that everything comes up stopped.

![Boot sequence](17-boot-sequence.svg)

Source: [17-boot-sequence.drawio](17-boot-sequence.drawio)

### 18. Order packing

A spreadsheet export and a few lines of shell become robot work, with the refusals the script can read back.

![Order packing flow](18-order-packing-flow.svg)

Source: [18-order-packing-flow.drawio](18-order-packing-flow.drawio)

### 19. Crash isolation

What each process's death can and cannot touch, the supervisor's restart budget and the processes that are deliberately not restarted.

![Crash isolation](19-crash-isolation.svg)

Source: [19-crash-isolation.drawio](19-crash-isolation.drawio)

### 20. Build and test

The host tests, the QNX build and image, the target test levels and the guards that run on every commit.

![Build and test](20-build-and-test.svg)

Source: [20-build-and-test.drawio](20-build-and-test.drawio)

## Colours

| Colour | Meaning |
| --- | --- |
| Blue | A QNX process |
| Teal | The host side (laptop) |
| Amber | Data and shared memory |
| Red | The safety monitor and the stop path |
| Grey | Neutral: users, files, notes |

## Editing

Open a `.drawio` file in draw.io (desktop or the web editor), change it, and export it again as SVG with the same name. To export from the command line:

```
draw.io -x -f svg -e -b 10 --theme light --embed-svg-fonts false -o 01-overview.svg 01-overview.drawio
```
