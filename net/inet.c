/* From raw frames to a stream of bytes. One connection at a time: the browser
 * asks for one thing after another, which keeps this small. */
#include "net.h"
#include "../drivers/drivers.h"

static u32 my_ip, my_mask, gateway, dns, server;
static u8 packet[MAX_FRAME], out[MAX_FRAME];
volatile bool *inet_cancel;
const char *tcp_error;
static const u8 everyone[6] = { 255, 255, 255, 255, 255, 255 };

static u16 get16(const u8 *p) { return p[0] << 8 | p[1]; }
static u32 get32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void put16(u8 *p, u16 v) { p[0] = v >> 8; p[1] = v; }
static void put32(u8 *p, u32 v) { put16(p, v >> 16); put16(p + 2, v); }
static u32 add_up(const u8 *p, size_t n, u32 sum) { for (; n > 1; p += 2, n -= 2) sum += get16(p); if (n) sum += p[0] << 8; return sum; }
static u16 finish(u32 sum) { while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16); return ~sum; }
static bool give_up(void) { return inet_cancel && *inet_cancel; }

/* --- Who has this address? (ARP) ------------------------------------------------ */
static struct { u32 ip; u8 mac[6]; } known[8];
static int known_at;
static void arp(int what, u32 ip, const u8 *to) {
    u8 f[42] = {0};
    memcpy(f, to, 6); memcpy(f + 6, net_mac, 6); put16(f + 12, 0x0806);
    put16(f + 14, 1); put16(f + 16, 0x0800); f[18] = 6; f[19] = 4; put16(f + 20, what);
    memcpy(f + 22, net_mac, 6); put32(f + 28, my_ip);
    if (what == 2) memcpy(f + 32, to, 6);
    put32(f + 38, ip);
    net_send(f, 42);
}
static const u8 *mac_of(u32 ip) { for (int i = 0; i < 8; i++) if (known[i].ip == ip && ip) return known[i].mac; return NULL; }

static void send_ip(u32 to, const u8 *mac, int protocol, size_t n) {   /* the inside is already at out + 34 */
    static u16 id;
    u8 *h = out + 14;
    memcpy(out, mac, 6); memcpy(out + 6, net_mac, 6); put16(out + 12, 0x0800);
    memset(h, 0, 20);
    h[0] = 0x45; put16(h + 2, 20 + n); put16(h + 4, ++id); h[6] = 0x40; h[8] = 64; h[9] = protocol;
    put32(h + 12, my_ip); put32(h + 16, to);
    put16(h + 10, finish(add_up(h, 20, 0)));
    net_send(out, 34 + n);
}
static void send_udp(u32 to, const u8 *mac, u16 from_port, u16 to_port, const u8 *data, size_t n) {
    u8 *u = out + 34;
    put16(u, from_port); put16(u + 2, to_port); put16(u + 4, 8 + n); put16(u + 6, 0);
    memcpy(u + 8, data, n);
    send_ip(to, mac, 17, 8 + n);
}

/* --- What arrives ------------------------------------------------------------------ */
static struct { u16 port, from; u32 ip; u8 data[1472]; volatile size_t n; } mail;     /* the UDP answer we wait for */
#define ROOM 65536                                  /* a power of two */
static struct {
    enum { CLOSED, CALLING, OPEN } state;
    u32 ip, seq, acked, ack;                        /* seq: next we send. acked: what they have. ack: next we expect */
    u16 port, local;
    u8 mac[6];
    u8 *ring; u32 in, taken;                        /* what came and was not read yet */
    bool ended, reset;
} tcp;
static void send_tcp(int flags, const void *data, size_t n) {
    u8 *t = out + 34;
    size_t head = flags & 2 ? 24 : 20;
    memset(t, 0, head);
    put16(t, tcp.local); put16(t + 2, tcp.port); put32(t + 4, tcp.seq); put32(t + 8, flags & 16 ? tcp.ack : 0);
    t[12] = head << 2; t[13] = flags;
    u32 room = ROOM - (tcp.in - tcp.taken);
    put16(t + 14, room > 65535 ? 65535 : room);
    if (flags & 2) { t[20] = 2; t[21] = 4; put16(t + 22, 1460); }
    if (n) memcpy(t + head, data, n);
    u8 pseudo[12];
    put32(pseudo, my_ip); put32(pseudo + 4, tcp.ip); pseudo[8] = 0; pseudo[9] = 6; put16(pseudo + 10, head + n);
    put16(t + 16, finish(add_up(t, head + n, add_up(pseudo, 12, 0))));
    send_ip(tcp.ip, tcp.mac, 6, head + n);
}
static void got_tcp(const u8 *ip, const u8 *t, size_t n) {
    if (n < 20 || tcp.state == CLOSED || get32(ip + 12) != tcp.ip || get16(t) != tcp.port || get16(t + 2) != tcp.local) return;
    u8 pseudo[12];
    memcpy(pseudo, ip + 12, 8); pseudo[8] = 0; pseudo[9] = 6; put16(pseudo + 10, n);
    if (finish(add_up(t, n, add_up(pseudo, 12, 0)))) return;            /* damaged on the way */
    size_t head = (t[12] >> 4) * 4;
    int flags = t[13];
    if (head < 20 || head > n) return;
    u32 seq = get32(t + 4), ack = get32(t + 8);
    const u8 *data = t + head;
    n -= head;
    if (tcp.state == CALLING) {
        if (flags & 4 && ack == tcp.seq + 1) { tcp.reset = true; return; }
        if ((flags & 0x12) != 0x12 || ack != tcp.seq + 1) return;
        tcp.seq = tcp.acked = ack; tcp.ack = seq + 1; tcp.state = OPEN;
        send_tcp(16, NULL, 0);
        return;
    }
    if (flags & 4) { if (seq == tcp.ack) tcp.reset = true; return; }    /* only a well-aimed one counts */
    if (flags & 16 && (int)(ack - tcp.acked) > 0 && (int)(ack - tcp.seq) <= 0) tcp.acked = ack;
    if (!n && !(flags & 1) && seq == tcp.ack) return;       /* any other empty one is asking "still there?" */
    u32 old = tcp.ack - seq;                        /* how much of it we have already */
    if ((int)old >= 0 && old <= n) {
        size_t fresh = n - old;
        if (fresh <= ROOM - (tcp.in - tcp.taken)) {
            for (size_t i = 0; i < fresh; ) {
                size_t at = tcp.in & (ROOM - 1), k = ROOM - at < fresh - i ? ROOM - at : fresh - i;
                memcpy(tcp.ring + at, data + old + i, k); i += k; tcp.in += k;
            }
            tcp.ack += fresh;
            if (flags & 1 && !tcp.ended) { tcp.ended = true; tcp.ack++; }
        }
    }
    send_tcp(16, NULL, 0);                          /* also when it is not the next piece: "still waiting for this" */
}
void inet_packet(const u8 *f, size_t n) {           /* [interrupts off] */
    if (n < 42) return;
    int type = get16(f + 12);
    if (type == 0x0806 && get16(f + 16) == 0x0800) {
        u32 ip = get32(f + 28);
        if (!my_ip || get32(f + 38) != my_ip || (ip & my_mask) != (my_ip & my_mask)) return;
        int i = 0;
        while (i < 8 && known[i].ip != ip) i++;
        if (i == 8) i = known_at++ % 8;
        known[i].ip = ip; memcpy(known[i].mac, f + 22, 6);
        if (get16(f + 20) == 1) arp(2, ip, f + 22);
        return;
    }
    const u8 *h = f + 14;
    size_t head = (h[0] & 15) * 4, all = get16(h + 2);
    if (type != 0x0800 || h[0] >> 4 != 4 || head < 20 || all < head || all > n - 14 || finish(add_up(h, head, 0)) || get16(h + 6) & 0x3FFF) return;
    if (my_ip && get32(h + 16) != my_ip) return;
    const u8 *in = h + head;
    n = all - head;
    if (h[9] == 6) got_tcp(h, in, n);
    if (h[9] == 17 && n >= 8 && mail.port && get16(in + 2) == mail.port && get16(in) == mail.from && !mail.n && (!mail.ip || mail.ip == get32(h + 12))) {
        size_t len = get16(in + 4);
        if (len < 8 || len > n || len - 8 > sizeof mail.data) return;
        memcpy(mail.data, in + 8, len - 8); mail.n = len - 8;
    }
}
static void look(void) {                            /* take in what has come; Link does it when it is on */
    if (link_is_on()) { task_sleep(1); return; }
    size_t n;
    bool any = false;
    u64 f = lock();
    for (int i = 0; i < 32 && (n = net_receive(packet)); i++) { inet_packet(packet, n); any = true; }
    unlock(f);
    if (any) cpu_yield(); else task_sleep(1);
}
static bool wait_mail(u64 time) { for (u64 end = ticks + time; ticks < end && !give_up(); ) { look(); if (mail.n) return true; } return false; }

/* --- An address of our own (DHCP) ------------------------------------------------------ */
static size_t dhcp_ask(u8 *m, int kind, u32 id, u32 want) {
    memset(m, 0, 300);
    m[0] = m[1] = 1; m[2] = 6; put32(m + 4, id); m[10] = 0x80;
    memcpy(m + 28, net_mac, 6);
    put32(m + 236, 0x63825363);
    u8 *o = m + 240;
    *o++ = 53; *o++ = 1; *o++ = kind;
    if (want) { *o++ = 50; *o++ = 4; put32(o, want); o += 4; *o++ = 54; *o++ = 4; put32(o, server); o += 4; }
    *o++ = 55; *o++ = 3; *o++ = 1; *o++ = 3; *o++ = 6;
    *o++ = 255;
    return 300;
}
static u64 lease_end;                               /* the network lends us our address for a while */
const char *inet_up(void) {
    if (my_ip && ticks < lease_end) return NULL;
    my_ip = 0;
    if (!net_open()) return "This computer has no network card that Chiral can use";
    static u8 m[300];
    u32 lease = 0, id, offer = 0, mask = 0, route = 0, names = 0;
    random_bytes(&id, 4);
    for (int step = 1, tries = 0; tries < 12 && !give_up(); tries++) {       /* 1 discover, 3 request */
        mail.n = 0; mail.port = 68; mail.from = 67; mail.ip = 0;
        size_t size = dhcp_ask(m, step, id, step == 3 ? offer : 0);
        u64 f = lock(); send_udp(0xFFFFFFFF, everyone, 68, 67, m, size); unlock(f);
        if (!wait_mail(HZ) || mail.n < 244 || get32(mail.data + 4) != id || mail.data[0] != 2) continue;
        int kind = 0;
        for (size_t i = 240; i + 1 < mail.n && mail.data[i] != 255; ) {
            const u8 *o = mail.data + i;
            if (!*o) { i++; continue; }
            if (i + 2 + o[1] > mail.n) break;
            if (o[0] == 53 && o[1]) kind = o[2];
            if (o[1] >= 4) { if (o[0] == 1) mask = get32(o + 2); if (o[0] == 3) route = get32(o + 2); if (o[0] == 6) names = get32(o + 2); if (o[0] == 54) server = get32(o + 2); if (o[0] == 51) lease = get32(o + 2); }
            i += 2 + o[1];
        }
        if (step == 1 && kind == 2) { offer = get32(mail.data + 16); step = 3; continue; }
        if (step == 3 && kind == 5) { mail.port = 0; my_mask = mask; gateway = route; dns = names ? names : route; lease_end = ticks + (u64)(lease < 120 ? 120 : lease) * HZ * 3 / 4; my_ip = offer; return NULL; }
        if (kind == 6) step = 1;
    }
    mail.port = 0;
    return "No answer from the network. Is it connected to the internet?";
}
static const char *reach(u32 ip, u8 mac[6]) {       /* the machine to hand it to: the target, or the way out */
    u32 next = (ip & my_mask) == (my_ip & my_mask) ? ip : gateway;
    for (int i = 0; i < 40 && !give_up(); i++) {
        const u8 *m = mac_of(next);
        if (m) { memcpy(mac, m, 6); return NULL; }
        if (i % 10 == 0) { u64 f = lock(); arp(1, next, everyone); unlock(f); }
        for (u64 end = ticks + HZ / 10; ticks < end && !mac_of(next); ) look();
    }
    return "The network does not answer";
}

/* --- Names to numbers (DNS) ---------------------------------------------------------------- */
static struct { char name[64]; u32 ip; u64 until; } names[16];
static int names_at;
const char *inet_find(const char *name, u32 *ip) {
    int part = 0, dots = 0;
    u32 v = 0;
    const char *c = name;
    for (; *c; c++) { if (*c == '.') { v = v << 8 | part; part = 0; dots++; } else if (*c >= '0' && *c <= '9' && part < 256) part = part * 10 + *c - '0'; else break; }
    if (!*c && dots == 3) { *ip = v << 8 | part; return NULL; }                 /* already a number */
    for (int i = 0; i < 16; i++) if (names[i].until > ticks && !strcmp(names[i].name, name)) { *ip = names[i].ip; return NULL; }
    u8 q[300], mac[6];
    u16 id, port;
    size_t n = 12;
    if (strlen(name) > 250) return "That address is too long";
    const char *e = reach(dns, mac);
    if (e) return e;
    for (int tries = 0; tries < 4 && !give_up(); tries++) {
        random_bytes(&id, 2); random_bytes(&port, 2);                           /* hard to guess, so hard to fake */
        port |= 0xC000;
        memset(q, 0, 12); put16(q, id); q[2] = 1; q[5] = 1;
        n = 12;
        for (const char *p = name; *p; ) {
            int len = 0;
            while (p[len] && p[len] != '.') len++;
            if (!len || len > 63) return "That is not a web address";
            q[n++] = len; memcpy(q + n, p, len); n += len; p += len;
            if (*p) p++;
        }
        q[n++] = 0; put16(q + n, 1); put16(q + n + 2, 1); n += 4;
        mail.n = 0; mail.port = port; mail.from = 53; mail.ip = dns;
        u64 f = lock(); send_udp(dns, mac, port, 53, q, n); unlock(f);
        if (!wait_mail(HZ * 2)) continue;
        const u8 *d = mail.data;
        size_t at = n, all = mail.n;
        if (all < n || get16(d) != id || !(d[2] & 0x80) || memcmp(d + 12, q + 12, n - 12)) continue;
        mail.port = 0;
        if ((d[3] & 15) == 3) return "There is no website with that name";
        for (int a = get16(d + 6); a > 0 && at < all; a--) {
            while (at < all && d[at] && d[at] < 0xC0) at += d[at] + 1;          /* skip its name */
            at += at < all && d[at] ? 2 : 1;
            if (at + 10 > all) break;
            int type = get16(d + at), len = get16(d + at + 8);
            u32 keep = get32(d + at + 4);
            at += 10;
            if (at + len > all) break;
            if (type == 1 && len == 4) {
                *ip = get32(d + at);
                int i = names_at++ % 16;
                strlcpy(names[i].name, name, 64); names[i].ip = *ip; names[i].until = strlen(name) < 64 ? ticks + (keep < 600 ? keep : 600) * HZ : 0;
                return NULL;
            }
            at += len;
        }
        return "There is no website with that name";
    }
    mail.port = 0;
    return "Could not look up that name";
}

/* --- TCP, from our side --------------------------------------------------------------------- */
const char *tcp_open(u32 ip, u16 port) {
    u8 mac[6];
    const char *e = reach(ip, mac);
    if (e) return e;
    if (!tcp.ring && !(tcp.ring = pages_alloc(ROOM / PAGE))) return "Not enough memory";
    u32 r[2];
    random_bytes(r, 8);
    u64 f = lock();
    u8 *ring = tcp.ring;
    memset(&tcp, 0, sizeof tcp);
    tcp.ring = ring; tcp.ip = ip; tcp.port = port; tcp.local = 0xC000 | (r[1] & 0x3FFF); tcp.seq = tcp.acked = r[0]; tcp.state = CALLING;
    memcpy(tcp.mac, mac, 6);
    unlock(f);
    tcp_error = NULL;
    for (int i = 0; i < 5 && !give_up(); i++) {
        f = lock(); if (tcp.state == CALLING) send_tcp(2, NULL, 0); unlock(f);
        for (u64 end = ticks + HZ * (i + 1); ticks < end && !give_up(); ) {
            look();
            if (tcp.state == OPEN) return NULL;
            if (tcp.reset) { tcp.state = CLOSED; return "That website refused the connection"; }
        }
    }
    tcp.state = CLOSED;
    return "That website does not answer";
}
const char *tcp_send(const void *data, size_t n) {
    const u8 *p = data;
    while (n) {                                     /* up to 4 pieces at once, then wait until they have them */
        size_t part = n > 4 * 1400 ? 4 * 1400 : n;
        u32 begin = tcp.seq;
        for (int i = 0; ; i++) {
            if (tcp.reset || i == 8 || give_up()) return tcp_error = give_up() ? "Stopped" : "The connection broke";
            u64 f = lock();
            for (size_t at = tcp.acked - begin; at < part; at += 1400) { tcp.seq = begin + at; send_tcp(24, p + at, part - at < 1400 ? part - at : 1400); }
            tcp.seq = begin + part;
            unlock(f);
            for (u64 end = ticks + HZ / 2 * (i + 1); ticks < end && tcp.acked != begin + part && !tcp.reset && !give_up(); ) look();
            if (tcp.acked == begin + part) break;
        }
        p += part; n -= part;
    }
    return NULL;
}
int tcp_read(void *to, size_t room) {
    for (u64 end = ticks + 20 * HZ; ; ) {
        if (give_up()) { tcp_error = "Stopped"; return -1; }      /* first, or a site that never stops talking could hold us */
        u32 have = tcp.in - tcp.taken;
        if (have) {
            if (have > room) have = room;
            u32 at = tcp.taken & (ROOM - 1), k = ROOM - at < have ? ROOM - at : have;
            bool was_full = ROOM - (tcp.in - tcp.taken) < 1460;
            memcpy(to, tcp.ring + at, k); memcpy((u8 *)to + k, tcp.ring, have - k);
            u64 f = lock();
            tcp.taken += have;
            if (was_full && tcp.state == OPEN) send_tcp(16, NULL, 0);           /* there is room again */
            unlock(f);
            return have;
        }
        if (tcp.ended) return 0;
        if (tcp.reset || tcp.state != OPEN) { tcp_error = "The connection broke"; return -1; }
        if (ticks > end) { tcp_error = "That website stopped answering"; return -1; }
        look();
    }
}
void tcp_close(void) {
    u64 f = lock();
    if (tcp.state == OPEN && !tcp.reset) { send_tcp(17, NULL, 0); tcp.seq++; send_tcp(20, NULL, 0); }   /* goodbye, and do not wait for an answer */
    tcp.state = CLOSED;
    unlock(f);
}

void inet_rest(void) { if (tcp.state == CLOSED && tcp.ring) { u64 f = lock(); u8 *r = tcp.ring; tcp.ring = NULL; unlock(f); pages_free(r, ROOM / PAGE); } }
static void cmd_net(char *a) {
    (void)a;
    if (!my_ip) { puts("Not connected yet. It connects when you open a page.\n"); return; }
    #define IP(v) (v) >> 24, (v) >> 16 & 255, (v) >> 8 & 255, (v) & 255
    kprintf("  this computer  %u.%u.%u.%u\n  way out        %u.%u.%u.%u\n  names from     %u.%u.%u.%u\n", IP(my_ip), IP(gateway), IP(dns));
}
COMMAND(net, "net", "this computer's place on the internet", cmd_net);
