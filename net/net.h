/* The internet, in four layers, each its own file:
 *   inet.c   an address for us (DHCP), names to numbers (DNS), and TCP, which
 *            turns lossy packets into a dependable stream of bytes
 *   tls.c    the lock on https: secrecy, and proof of who we are talking to
 *   x509.c   reading and checking certificates, which is that proof
 *   fetch.c  asking for a page or a picture (HTTP)
 * Nothing here runs until something asks for a page, and it stops soon after. */
#pragma once
#include "../kernel/kernel.h"

/* --- inet.c: call these from one task at a time ------------------------------- */
const char *inet_up(void);                          /* get an address, if we have none */
const char *inet_find(const char *name, u32 *ip);
const char *tcp_open(u32 ip, u16 port);
const char *tcp_send(const void *data, size_t n);
int  tcp_read(void *out, size_t room);              /* bytes; 0: the end; -1: it broke, see tcp_error */
void tcp_close(void);
void inet_rest(void);                               /* done for now: give memory back */
extern const char *tcp_error;
extern volatile bool *inet_cancel;                  /* set by someone else to make all of these give up */
void inet_packet(const u8 *frame, size_t n);        /* Link hands over what is not its own */

/* --- tls.c --------------------------------------------------------------------- */
const char *tls_open(const char *host);             /* over the open TCP connection */
const char *tls_send(const void *data, size_t n);
int  tls_read(void *out, size_t room);
void tls_close(void);                              /* forget the keys */

/* --- x509.c --------------------------------------------------------------------- */
struct slice { const u8 *p; size_t n; };
struct key { bool ec; int curve; struct slice a, b; };     /* RSA: number, exponent. EC: point */
/* certs[0] is the site's own. NULL if it is really host, vouched for by someone we trust. */
const char *x509_check(const struct slice *certs, int n, const char *host, struct key *site);
bool key_verify(const struct key *k, int scheme, const u8 *message, size_t n, const u8 *sig, size_t sig_n);     /* TLS scheme numbers */
void sha512_384(const void *data, size_t n, u8 out[48]);

/* --- fetch.c ---------------------------------------------------------------------- */
#define MAX_URL 1024
#define MAX_FETCH (3u << 20)
struct fetch {
    volatile enum { F_IDLE, F_WAITING, F_WORKING, F_DONE, F_FAILED } state;
    volatile bool cancel;
    char url[MAX_URL];                              /* where it ended up, after being sent elsewhere */
    char type[48], error[96];
    int status;
    bool secure;
    u8 *data; size_t pages; volatile size_t n;      /* give it back with fetch_free */
    u32 took;                                       /* thousandths of a second */
};
void fetch_start(struct fetch *f, const char *url);
bool url_join(char *out, const char *base, const char *to);
void fetch_free(struct fetch *f);                   /* also stops it */
