/* tls.c and x509.c on a normal computer, over an ordinary socket.
 *   secure PORT NAME YYYYMMDD    says "OK" and what the site sent, or why not */
#include "../../net/net.h"
#include "../../kernel/crypto.h"
int printf(const char *, ...); int atoi(const char *); int socket(int, int, int), connect(int, const void *, int); long read(int, void *, size_t), write(int, const void *, size_t); long getrandom(void *, size_t, unsigned);
static int s; static struct datetime now;
const char *tcp_error; volatile bool *inet_cancel;
const char *tcp_send(const void *d, size_t n) { return write(s, d, n) == (long)n ? NULL : "write failed"; }
int tcp_read(void *d, size_t n) { return read(s, d, n); }
struct datetime clock_read(void) { return now; }
void random_bytes(void *p, size_t n) { getrandom(p, n, 0); }
bool random_good(void) { return true; }
void *malloc(size_t); void free(void *); void *pages_alloc(size_t n) { return malloc(n * 4096); } void pages_free(void *p, size_t n) { (void)n; free(p); }
int main(int c, char **v) {
    (void)c;
    int d = atoi(v[3]);
    now = (struct datetime){ d / 10000, d / 100 % 100, d % 100, 12, 0, 0 };
    u8 a[16] = { 2, 0, atoi(v[1]) >> 8, atoi(v[1]), 127, 0, 0, 1 };
    s = socket(2, 1, 0);
    if (connect(s, a, 16)) { printf("no connection\n"); return 2; }
    const char *e = tls_open(v[2]);
    if (e) { printf("NO: %s\n", e); tls_close(); return 1; }
    char b[70000]; int n, all = 0;
    char q[] = "GET / HTTP/1.0\r\n\r\n";
    if ((e = tls_send(q, sizeof q - 1))) { printf("NO: %s\n", e); return 1; }
    while ((n = tls_read(b, sizeof b)) > 0) all += n;
    printf("OK %d bytes%s%s\n", all, n < 0 ? ", then " : "", n < 0 ? tcp_error : "");
    tls_close();
    return 0;
}
