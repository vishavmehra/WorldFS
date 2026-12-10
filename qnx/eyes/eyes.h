/* qnx/eyes/eyes.h -- the interfaces between the files of wfs-eyes. Built with qcc, not run.
 *
 * wfs-eyes receives the camera frames over TCP, runs lane L3's pure geometry (frame.h) on the
 * depth image, publishes the detections for wfs-scene, and asks the coprocessor to name the
 * objects it has not seen before. It never blocks geometry on a model call (architecture 5.1):
 * model questions go through a mailbox to a second thread.
 *
 * What is pure and not here: the frame record parser (framerec.h), the JPEG decoder (jpeg.h),
 * the geometry chain (frame.h) and the line protocol (coproc_proto.h). The files that move bytes
 * between the sockets and those (intake.c, detect.c, coproc_client.c, labeler.c, pipeline.c) are
 * pure too: they reach the OS only through sockio.h and the few functions eyes_priv.h names, and
 * io.c, loop.c and main.c are the glue behind them (tests/contracts/c_pure_files.sh).
 */
#ifndef WFS_EYES_H
#define WFS_EYES_H

#include <stddef.h>
#include <stdint.h>

#include "config.h"
#include "coproc_proto.h"
#include "framerec.h"
#include "ipc.h"
#include "shm.h"

#define WFS_EYES_STACK_BYTES  (256u * 1024u)  /* CONFIG-REQUEST: pipeline thread stack */
#define WFS_EYES_RECONNECT_S  2               /* CONFIG-REQUEST: wait between connection attempts */

/* One frame as received. The buffers are owned by intake.c (static) and are valid until the next
 * eyes_intake_read(). */
typedef struct {
    framerec_t      rec;         /* the validated header (rec.hdr), lengths and has_depth */
    const uint16_t *depth_mm;    /* width * height, millimetres, 0 = no reading; NULL: no depth */
    const uint8_t  *jpeg;        /* the colour section as received (what DETECT sends) */
    size_t          jpeg_len;
    const uint8_t  *rgb;         /* decoded RGB888, stride 3 * width; NULL: could not be decoded */
} eyes_frame_t;

/* intake.c. */
int  eyes_intake_connect(const char *host, uint16_t port);      /* fd, or -1 */
/* Read, validate and decode one frame record. 0 ok; -1 connection closed, too slow, or a
 * protocol violation: the caller closes the socket and reconnects. A JPEG that does not decode
 * is not a violation: the frame comes back with rgb NULL (no colour, no crops). One whose size
 * is not the header's is (SEC-89, intake_colour.h): -1. */
int  eyes_intake_read(int fd, eyes_frame_t *f);

/* coproc_client.c: the LABEL exchange. */
int  eyes_coproc_connect(const char *host, uint16_t port);      /* fd, or -1 */
/* Send one request (the line and its payload), read one reply line (without its "\n").
 * Returns the reply length, or -1 on a timeout, a closed socket or an over-long line. */
int  eyes_coproc_roundtrip(int fd, const void *req, size_t req_len, char *reply, size_t cap);

/* detect.c: the DETECT exchange, for frames that have no depth. */
#define EYES_DETECT_ANSWER   1       /* the model answered; *n boxes may be 0 */
#define EYES_DETECT_NONE     0       /* "NONE": no answer; the connection is fine */
#define EYES_DETECT_FAIL    (-1)     /* error, timeout, or a reply that does not parse: close */
/* Sends one DETECT request for the frame's JPEG and reads the head and k DET lines inside ONE
 * deadline. All k lines must be good, or the whole reply is dropped (coproc_proto.h). */
int  eyes_coproc_detect(int fd, uint32_t id, const eyes_frame_t *f, wfs_coproc_det_t *dets,
                        int max_dets, int *n);

#endif /* WFS_EYES_H */
