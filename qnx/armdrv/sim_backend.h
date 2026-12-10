/* qnx/armdrv/sim_backend.h -- UDP link from wfs-armdrv to the plant (technical-doc 6.4).
 *
 * UNVERIFIED DRAFT (POSIX sockets: needs the QNX 8.0 network stack at run time). One datagram
 * each way per tick. The records in ipc.h are byte for byte the datagrams, so nothing is
 * converted. A receive thread keeps the latest state in a sequence-locked slot, so the
 * resource-manager thread never waits on the network.
 */
#ifndef WFS_SIM_BACKEND_H
#define WFS_SIM_BACKEND_H

#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>

#include "ipc.h"

/* Port defaults from docs/env.template.md; main.c lets the environment override them.
 * Measured in QEMU by lane L20: the plant runs on Windows at the WSL gateway, NOT at 10.0.2.2
 * (that address is WSL itself). wfs-start exports WFS_HOST_ADDR from wfs.conf WFS_HOST_IP, and
 * WFS_PLANT_CMD_PORT / WFS_PLANT_STATE_PORT. There is no default address: main.c refuses to
 * start without WFS_HOST_ADDR (a wrong default looks healthy and reaches the wrong machine).
 * The state socket binds INADDR_ANY, and the plant answers to the fixed port 47002 (run_demo.sh
 * adds hostfwd udp::47002-:47002). Wire sizes 88 (cmd) and 192 (state) are pinned in ipc.h. */
#define WFS_ARM_PLANT_CMD_PORT    47001            /* CONFIG-REQUEST: move to config.h */
#define WFS_ARM_PLANT_STATE_PORT  47002            /* CONFIG-REQUEST: move to config.h */

typedef struct {
    int fd;
    int loopback;                   /* 1: no socket, commands come back as state (--loopback) */
    struct sockaddr_in plant;       /* where commands go */
    pthread_t rx;
    atomic_int run;
    atomic_uint seq;                /* odd while the receive thread writes */
    atomic_ullong t_rx_ns;          /* monotonic time of the last good datagram; 0 = none yet */
    wfs_arm_state_t state;
} sim_backend_t;

uint64_t sim_backend_now_ns(void);

/* Bind the state port, set the command destination, start the receive thread. 0 or -1. */
int sim_backend_open(sim_backend_t *b, const char *plant_ip, uint16_t cmd_port,
                     uint16_t state_port);

/* Loopback arm for runs without a plant (technical-doc 8): a position command becomes the next
 * state, a torque command leaves the joints where they are. Starts at mid-range. */
int sim_backend_open_loopback(sim_backend_t *b);

/* One command datagram out. 0 or -1. Never waits. */
int sim_backend_send_cmd(sim_backend_t *b, const wfs_arm_cmd_t *cmd);

/* Copy of the latest state. Returns -1 before the first datagram; else 0 and *age_ms is how
 * old it is. */
int sim_backend_latest(sim_backend_t *b, wfs_arm_state_t *out, uint32_t *age_ms);

void sim_backend_close(sim_backend_t *b);

#endif /* WFS_SIM_BACKEND_H */
