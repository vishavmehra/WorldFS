/* qnx/hive/hive.h -- the hive link: framing, mutual authentication and encrypted records between
 * two WorldFS machines (P1-15). Pure C: no OS call, no allocation, no clock, no global. Everything
 * that touches a socket, a file or a clock is the glue's job (GLUE CONTRACT, below).
 *
 * Why it exists: a remote machine's world appears at /net/<machine>/world. Qnet, which carried /net
 * on QNX, is discontinued in 8.0, so the link is TCP (io-sock) and this module makes it safe to
 * use across a network that is not trusted.
 *
 * ---- What the link gives, and does not give ----------------------------------------------------
 * Gives: both ends prove they hold the same pre-shared key (PSK) before any record is accepted;
 * every record is encrypted and authenticated (ChaCha20-Poly1305), numbered, and bound to its
 * place in the stream, so a record that is altered, dropped, repeated or reordered kills the
 * session; a clean close is a record of its own, so a connection cut by a third party is told
 * apart from a goodbye; the machine names are part of what is proved, so a key shared between A
 * and B does not let A pose as C.
 * Does not give: forward secrecy (a recorded session can be read by whoever later gets the PSK;
 * the upgrade is an X25519 exchange mixed into the key derivation, not done here), protection from
 * traffic analysis (record sizes show), or availability (anyone who can reach the port can make it
 * close). The PSK is the whole secret: 16 to 64 random bytes per pair of machines, never typed,
 * never in git, readable by wfs-tree only (mode 0600). Nonces must come from a real random source.
 *
 * ---- Wire format -------------------------------------------------------------------------------
 * Every message is a frame:  length (2 bytes, big endian)  body (length bytes).  The length is 1 to
 * HIVE_BODY_MAX. Three handshake bodies, in the clear, then records:
 *   M1 initiator -> responder  'W' 'H' 1 1  idlen  id  nonce_i[32]
 *   M2 responder -> initiator  'W' 'H' 1 2  nonce_r[32]  proof_r[32]
 *   M3 initiator -> responder  'W' 'H' 1 3  proof_i[32]
 *   record, both ways, after M3: ciphertext || 16-byte tag of
 *       AEAD(key of that direction, nonce = 4 zero bytes || counter (8 bytes, big endian),
 *            aad = the 2 length bytes, plaintext = kind (1 byte) || payload)
 * th      = SHA-256("wfs-hive-v1" || len(id_i) id_i || len(id_r) id_r || nonce_i || nonce_r)
 * proof_r = HMAC(PSK, "wfs-hive-v1 responder" || th)
 * proof_i = HMAC(PSK, "wfs-hive-v1 initiator" || th)
 * keys    = HKDF-SHA-256(salt = th, ikm = PSK, info = "wfs-hive-v1 keys", L = 64): the first 32
 *           bytes carry initiator -> responder, the last 32 responder -> initiator.
 * kind is 0 (data) or 1 (close, no payload). The counter of each direction starts at 0.
 *
 * ---- GLUE CONTRACT: what the io-sock / resource-manager lane must call -------------------------
 * The pure calls below use no QNX header (stddef.h, stdint.h, string.h only). The glue is
 * expected to use these POSIX calls, each of which must be checked against the SDP 8.0 headers
 * when written (VERIFY IN QNX 8.0): socket, bind, listen, accept, connect, send, recv, poll,
 * close on AF_INET SOCK_STREAM with TCP_NODELAY (sys/socket.h, netinet/in.h, netinet/tcp.h,
 * sys/poll.h, all on tools/check_includes.sh's list); a read of 32 bytes from /dev/random for
 * each nonce (VERIFY IN QNX 8.0 that the random service runs at boot); open and read of the PSK
 * file. Resource manager: /net/<machine>/world is attached with resmgr_attach (sys/resmgr.h) once
 * per machine that completes a handshake, the machine name being hive_hs_peer() (already checked
 * to be a safe path segment); VERIFY IN QNX 8.0 how a name under /net is attached and detached.
 *
 *   dial (initiator): connect(); nonce = 32 bytes of /dev/random;
 *       hive_hs_start_initiator(&hs, me, peer, psk, psk_len, nonce);
 *       hive_hs_initiator_hello(&hs, body, cap, &n); hive_frame_encode(frame, cap, body, n, &fn);
 *       send(all of frame); then loop: recv(); hive_rx_feed(&rx, buf, got, &used) until
 *       HIVE_RX_FRAME (a negative result: close); then
 *       hive_hs_initiator_finish(&hs, hive_rx_body(&rx), hive_rx_body_len(&rx), m3, cap, &m3n,
 *                                &sess); hive_rx_reset(&rx); hive_frame_encode() the M3; send().
 *   listen (responder): accept(); nonce = 32 bytes of /dev/random;
 *       hive_hs_start_responder(&hs, me, nonce); read one frame as above;
 *       hive_hs_responder_read_hello(&hs, body, len); name = hive_hs_peer(&hs); find that peer's
 *       PSK (none, or the name is not allowed: close, say nothing);
 *       hive_hs_responder_reply(&hs, psk, psk_len, m2, cap, &m2n); frame it; send();
 *       read one frame; hive_hs_responder_finish(&hs, body, len, &sess).
 *   records: hive_seal(&sess, HIVE_KIND_DATA, payload, n, frame, cap, &fn); send(all of frame).
 *       recv(); hive_rx_feed(); on HIVE_RX_FRAME: hive_open(&sess, hive_rx_body(&rx),
 *       hive_rx_body_len(&rx), &kind, &payload, &n); use payload; hive_rx_reset(&rx).
 *   goodbye: hive_seal(&sess, HIVE_KIND_CLOSE, NULL, 0, ...); send(); close().
 *   Any negative return, any recv() of 0 or error, any timeout: close() the socket, then
 *   hive_session_wipe(&sess) and hive_hs_wipe(&hs). Never use a session after a failure.
 *   Timeouts are the glue's (poll with WFS_HIVE_HS_TIMEOUT_MS for each handshake message); there
 *   is no clock in here. One session is used by one thread at a time.
 */
#ifndef WFS_HIVE_H
#define WFS_HIVE_H

#include <stddef.h>
#include <stdint.h>

#include "crypto.h"

/* Limits and defaults the glue and the config doc will want in one place. */
#define WFS_HIVE_PORT           47030u        /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_PAYLOAD_MAX    4096u         /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_ID_MAX         32u           /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_PSK_MIN        16u           /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_PSK_MAX        64u           /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_RECORD_LIMIT   0xffffffffu   /* CONFIG-REQUEST: move to config.h */
#define WFS_HIVE_HS_TIMEOUT_MS  5000u         /* CONFIG-REQUEST: move to config.h */

#define HIVE_FRAME_HDR      2u
#define HIVE_RECORD_OVERHEAD (1u + HIVE_AEAD_TAG_LEN)          /* the kind byte and the tag */
#define HIVE_BODY_MAX       (WFS_HIVE_PAYLOAD_MAX + HIVE_RECORD_OVERHEAD)
#define HIVE_FRAME_MAX      (HIVE_FRAME_HDR + HIVE_BODY_MAX)
#define HIVE_NONCE_LEN      32u
#define HIVE_PROOF_LEN      32u
#define HIVE_M1_MAX         (5u + WFS_HIVE_ID_MAX + HIVE_NONCE_LEN)
#define HIVE_M2_LEN         (4u + HIVE_NONCE_LEN + HIVE_PROOF_LEN)
#define HIVE_M3_LEN         (4u + HIVE_PROOF_LEN)

#define HIVE_KIND_DATA      0u
#define HIVE_KIND_CLOSE     1u

/* ---- machine names ------------------------------------------------------------------------ */

/* 1 if s (len bytes, no NUL needed) is a machine name: 1 to WFS_HIVE_ID_MAX characters of
 * [a-z0-9.-], the first an a-z or 0-9, the last not a dot. That makes it a safe path segment for
 * /net/<machine>, and never "." or "..". */
int hive_id_valid(const char *s, size_t len);

/* ---- framing ------------------------------------------------------------------------------ */

/* Writes length(2, big endian) and body into out. HIVE_ERR_ARG when body_len is 0 or above
 * HIVE_BODY_MAX, HIVE_ERR_SHORT when cap is below body_len + 2. */
int hive_frame_encode(uint8_t *out, size_t cap, const uint8_t *body, size_t body_len,
                      size_t *out_len);

typedef struct {
    uint8_t buf[HIVE_FRAME_MAX];
    size_t  have;                /* bytes in buf                                   */
    uint8_t state;               /* 0 collecting, 1 a frame is ready, 2 the stream is bad */
} hive_rx_t;

#define HIVE_RX_NEED   0         /* more bytes are needed */
#define HIVE_RX_FRAME  1         /* a whole frame is in hand: hive_rx_body(), hive_rx_reset() */

void hive_rx_init(hive_rx_t *rx);
/* Takes bytes from in, never more than finish the current frame, and says how many in *used. A
 * length of 0 or above HIVE_BODY_MAX is HIVE_ERR_FORMAT as soon as the two length bytes are in: the
 * stream cannot be trusted any more and the connection must be closed. Feeding while a frame is
 * waiting, or after an error, is HIVE_ERR_STATE. */
int hive_rx_feed(hive_rx_t *rx, const uint8_t *in, size_t len, size_t *used);
uint8_t *hive_rx_body(hive_rx_t *rx);              /* NULL unless a frame is ready */
size_t hive_rx_body_len(const hive_rx_t *rx);      /* 0 unless a frame is ready    */
/* Forgets the frame and its bytes, ready for the next. */
void hive_rx_reset(hive_rx_t *rx);

/* ---- a session: the records after the handshake -------------------------------------------- */

#define HIVE_S_NONE    0u        /* never opened, or wiped: it can send and open nothing */
#define HIVE_S_OPEN    1u
#define HIVE_S_CLOSED  2u        /* the peer sent its close record: nothing more will come, but we
                                  * may still answer, and close in our turn */
#define HIVE_S_DEAD    3u        /* a record failed: the keys are wiped, close the connection */

typedef struct {
    uint8_t  k_send[HIVE_AEAD_KEY_LEN];
    uint8_t  k_recv[HIVE_AEAD_KEY_LEN];
    uint64_t n_send;             /* records sealed so far                          */
    uint64_t n_recv;             /* records opened so far                          */
    uint64_t limit;              /* records one key may carry each way; tests lower it */
    uint8_t  state;              /* HIVE_S_*                                       */
    uint8_t  sent_close;
} hive_session_t;

/* Seals one record into out as a whole frame (length, ciphertext, tag), out_len bytes of it.
 * kind HIVE_KIND_DATA with 0 to WFS_HIVE_PAYLOAD_MAX bytes, or HIVE_KIND_CLOSE with none (and
 * nothing may be sealed after it). HIVE_ERR_ARG for a bad kind or length, HIVE_ERR_SHORT when cap
 * is below n + 19, HIVE_ERR_STATE when the session was never open, is dead, or has said goodbye,
 * HIVE_ERR_EXHAUSTED at the record limit: shake hands again. payload must not overlap out. */
int hive_seal(hive_session_t *s, uint8_t kind, const uint8_t *payload, size_t n, uint8_t *out,
              size_t cap, size_t *out_len);
/* Opens the body of one frame IN PLACE (body is ciphertext then tag, body_len bytes). On success
 * *kind, *payload (a pointer into body) and *payload_len say what came. A record that does not
 * verify, is out of order, is repeated, has a kind that is not 0 or 1, or a close with a payload,
 * kills the session (HIVE_S_DEAD, keys wiped) and returns HIVE_ERR_AUTH or HIVE_ERR_FORMAT.
 * HIVE_ERR_STATE when the session is not open. */
int hive_open(hive_session_t *s, uint8_t *body, size_t body_len, uint8_t *kind, uint8_t **payload,
              size_t *payload_len);
void hive_session_wipe(hive_session_t *s);

/* ---- the handshake ------------------------------------------------------------------------- */

typedef struct {
    uint8_t  state;
    uint8_t  initiator;
    uint8_t  psk_len;
    uint8_t  id_me_len, id_peer_len;
    char     id_me[WFS_HIVE_ID_MAX + 1];
    char     id_peer[WFS_HIVE_ID_MAX + 1];
    uint8_t  nonce_me[HIVE_NONCE_LEN];
    uint8_t  nonce_peer[HIVE_NONCE_LEN];
    uint8_t  psk[WFS_HIVE_PSK_MAX];
} hive_hs_t;

/* Every step returns HIVE_OK, or: HIVE_ERR_ARG (bad argument: a name, a key length, an all-zero
 * nonce, a buffer), HIVE_ERR_STATE (a step out of order), HIVE_ERR_SHORT (out buffer too small),
 * HIVE_ERR_FORMAT (the peer's message is not one of ours), HIVE_ERR_AUTH (the peer's proof is
 * wrong: wrong key, wrong name, or not the peer). After HIVE_ERR_FORMAT or HIVE_ERR_AUTH the
 * handshake is wiped and over. The nonce is 32 bytes from a real random source, used once. Names
 * are NUL-terminated strings. */

int hive_hs_start_initiator(hive_hs_t *hs, const char *me, const char *peer, const uint8_t *psk,
                            size_t psk_len, const uint8_t nonce[HIVE_NONCE_LEN]);
int hive_hs_initiator_hello(hive_hs_t *hs, uint8_t *out, size_t cap, size_t *out_len);
/* Checks M2 and writes M3 into m3; the session is open for sending as soon as M3 is sent. */
int hive_hs_initiator_finish(hive_hs_t *hs, const uint8_t *m2, size_t m2_len, uint8_t *m3,
                             size_t m3_cap, size_t *m3_len, hive_session_t *s);

int hive_hs_start_responder(hive_hs_t *hs, const char *me, const uint8_t nonce[HIVE_NONCE_LEN]);
/* Reads M1. Then hive_hs_peer() is who says it is calling; nothing is proved yet. */
int hive_hs_responder_read_hello(hive_hs_t *hs, const uint8_t *m1, size_t m1_len);
/* The name the other side gave (responder, after M1) or is expected to have (initiator). NULL
 * before that, after a failure and after the handshake is done. Valid until the next call. */
const char *hive_hs_peer(const hive_hs_t *hs);
/* Writes M2 using the PSK that belongs to hive_hs_peer(). */
int hive_hs_responder_reply(hive_hs_t *hs, const uint8_t *psk, size_t psk_len, uint8_t *m2,
                            size_t m2_cap, size_t *m2_len);
/* Checks M3; on success the session is open. */
int hive_hs_responder_finish(hive_hs_t *hs, const uint8_t *m3, size_t m3_len, hive_session_t *s);
void hive_hs_wipe(hive_hs_t *hs);

#endif /* WFS_HIVE_H */
