/* CHIRAL LINK: computers on the same cable or local network, working as one.
 *
 * HOW THEY MEET. Each computer picks a random number when Link starts and
 * announces it once a second ("hello"). Both sides then mix the two random
 * numbers with the secret code they share, and get the same keys without ever
 * sending the code. A computer with a different code gets different keys, so
 * nothing it sends makes sense and it is ignored.
 *
 * WHAT THEY SAY. After hello, every packet is encrypted and sealed
 * (ChaCha20-Poly1305), with one key for each direction. Each has a number that
 * must be higher than the last, so a recording cannot be played back. That has
 * to hold even after a computer leaves and returns, so we remember how far each
 * one had counted for as long as our own random number stays the same.
 *
 * A message (up to 40 KB) travels in pieces of 1 KB. Each piece is repeated
 * until the other side confirms it, so a bad cable only makes things slower.
 *
 * The network is a hostile place: every length and number that comes from it is
 * checked before use. */
#include "kernel.h"
#include "crypto.h"
#include "../drivers/drivers.h"

#define PIECE 1024
#define MAX_MESSAGE (40 * 1024)
#define MAX_PEERS 8
#define MAX_JOBS 4
#define LINE_MAX_CODE 64
#define GONE_AFTER (5 * HZ)
enum { PING = 1, ACK = 2, /* LINK_RUN... from kernel.h, */ REPLY = 7 };

struct wire {                                   /* the readable part of a packet */
    u8 to[6], from[6], ether_type[2];
    u8 magic[2], version, sealed;
    u8 session[8];                              /* sealed: start of the sender's random number */
    u64 number;
    u16 length;
} __attribute__((packed));
struct inner {                                  /* the start of the sealed part */
    u32 kind, id, reply_to, total, offset;
} __attribute__((packed));

static struct peer {
    u32 id;                                     /* 0 = free; never used twice */
    bool trusted;                               /* it proved it knows the code */
    u8 mac[6], hello[16], send_key[32], receive_key[32];
    u64 received, last_seen;
    char name[16], arch[8];
    u32 finished[16], finished_at;              /* messages we already have in full */
} peers[MAX_PEERS];
static struct outgoing { bool used; u32 peer, id, kind, reply_to; u8 *data; u32 n, confirmed; u64 next_try; int tries; } outgoing[16];
static struct incoming { bool used; u32 peer, id, kind, reply_to; u8 *data; u32 n, got; u64 last; } incoming[8];
static struct request { bool used, done, failed; u32 peer, id; u8 *reply; size_t n; } requests[12];
static struct job { bool used; u32 peer, id, kind; u8 *data; u32 n; } jobs[MAX_JOBS];

static volatile bool on;
volatile u32 link_files_received, link_clips_received;
char link_last_file[MAX_NAME];
static bool running;
static u8 my_hello[16];
static u64 sent;                                /* never repeats, whoever we talk to */
static struct { u8 hello[16]; u64 received; } past[32];
static int past_n;
static u32 next_id = 1;
static u8 packet[MAX_FRAME];
/* All of this is shared between tasks. Functions marked [locked] must be called
 * with interrupts off; they are short and never sleep. */

/* The internet shares our network card. A stand-in, if it was left out of the build. */
__attribute__((weak)) void inet_packet(const u8 *frame, size_t n) { (void)frame; (void)n; }

static struct peer *peer_by_id(u32 id) {
    for (int i = 0; id && i < MAX_PEERS; i++) if (peers[i].id == id) return &peers[i];
    return NULL;
}

/* --- Sending --------------------------------------------------------------- */
static void put_header(struct wire *w, const u8 *to, bool sealed) {
    memcpy(w->to, to, 6);
    memcpy(w->from, net_mac, 6);
    w->ether_type[0] = 0x88; w->ether_type[1] = 0xB5;   /* set aside for local experiments */
    w->magic[0] = 'C'; w->magic[1] = 'L'; w->version = 1; w->sealed = sealed;
}
static void say_hello(void) {
    static const u8 everyone[6] = { 255, 255, 255, 255, 255, 255 };
    u8 p[20 + 16];
    put_header((struct wire *)p, everyone, false);
    memcpy(p + 18, my_hello, 16);
    net_send(p, 18 + 16);
}
/* [locked] */
static void send_sealed(struct peer *to, const struct inner *head, const void *data, size_t n) {
    static u8 out[MAX_FRAME];
    struct wire *w = (struct wire *)out;
    u8 *body = out + sizeof *w, nonce[12] = {0};
    put_header(w, to->mac, true);
    memcpy(w->session, my_hello, 8);
    w->number = ++sent;
    w->length = sizeof *head + n;
    memcpy(body, head, sizeof *head);
    memcpy(body + sizeof *head, data, n);
    memcpy(nonce, &w->number, 8);
    seal(to->send_key, nonce, w, sizeof *w, body, w->length);
    net_send(out, sizeof *w + w->length + 16);
}
static void ping(struct peer *p) {
    char about[24] = {0};
    strlcpy(about, settings.link_name, 16);
    strlcpy(about + 16, ARCH_NAME, 8);
    send_sealed(p, &(struct inner){ .kind = PING }, about, 24);
}
static void send_piece(struct outgoing *o) {
    struct peer *p = peer_by_id(o->peer);
    u32 n = o->n - o->confirmed;
    if (p) send_sealed(p, &(struct inner){ o->kind, o->id, o->reply_to, o->n, o->confirmed },
                       o->data + o->confirmed, n < PIECE ? n : PIECE);
    o->next_try = ticks + 5 + o->tries * 2;
}
/* Takes over data, which must come from kmalloc. Returns the message's number,
 * or 0 if it could not be queued. */
static u32 send_message(u32 peer, u32 kind, u32 reply_to, u8 *data, u32 n) {
    u64 f = lock();
    u32 id = 0;
    for (int i = 0; i < 16 && !id && n && n <= MAX_MESSAGE && peer_by_id(peer); i++) {
        if (outgoing[i].used) continue;
        id = next_id++;
        outgoing[i] = (struct outgoing){ true, peer, id, kind, reply_to, data, n, 0, 0, 0 };
        send_piece(&outgoing[i]);
    }
    unlock(f);
    if (!id) kfree(data);
    return id;
}
static void reply(const struct job *j, bool failed, const void *data, size_t n) {
    u8 *m = kmalloc(n + 1);
    if (!m) return;
    m[0] = failed;
    memcpy(m + 1, data, n);
    for (int i = 0; i < 50; i++) {              /* all slots busy? wait for one */
        if (send_message(j->peer, REPLY, j->id, m, n + 1)) return;
        if (!(m = kmalloc(n + 1))) return;
        m[0] = failed; memcpy(m + 1, data, n);
        task_sleep(10);
    }
    kfree(m);
}
static void reply_error(const struct job *j, const char *why) { reply(j, true, why, strlen(why)); }

/* --- Doing what a peer asks. Each request gets its own short-lived task ---- */
static void do_job(int slot) {
    struct job *j = &jobs[slot];                /* data always ends with an extra 0 */
    if (j->kind == LINK_RUN) {
        struct capture out = { kmalloc(1024), 0, 1024 };
        if (out.text) {
            task_current()->out = &out;
            run_command((char *)j->data, true);
            task_current()->out = NULL;
            reply(j, false, out.text, out.used);
            kfree(out.text);
        } else reply_error(j, "out of memory");
    } else if (j->kind == LINK_GET) {
        fs_lock();
        struct file *f = fs_find((char *)j->data);
        size_t n = f ? f->size : 0;
        bool big = n > MAX_FILE_SIZE;
        u8 *copy = big ? NULL : kmalloc(n + 1);
        if (copy) memcpy(copy, f ? fs_data(f) : NULL, n);
        fs_unlock();
        if (!f) reply_error(j, "no such file there");
        else if (big) reply_error(j, "Link cannot send files over 32 KB yet");
        else if (!copy) reply_error(j, "out of memory");
        else reply(j, false, copy, n);
        kfree(copy);
    } else if (j->kind == LINK_PUT) {           /* replace?, name, 0, contents */
        const char *name = (char *)j->data + 1, *e;
        size_t start = 1 + strlen(name) + 1;
        if (start > j->n || strlen(name) >= MAX_NAME) e = "damaged request";
        else {
            fs_lock();
            struct file *f = fs_find(name);
            bool same = f && f->size == j->n - start && !memcmp(fs_data(f), j->data + start, f->size);
            if (f && !same && !j->data[0]) e = "a different file with that name is already there (add ! to replace it)";
            else e = same ? NULL : fs_write(name, j->data + start, j->n - start);
            fs_unlock();
        }
        if (!e) { strlcpy(link_last_file, name, MAX_NAME); link_files_received++; }
        if (e) reply_error(j, e); else reply(j, false, "", 0);
    }
    kfree(j->data);
    j->used = false;
}

/* --- Receiving. Everything here is [locked] -------------------------------- */
static void deliver(struct peer *p, u32 id, u32 kind, u32 reply_to, u8 *data, u32 n) {
    if (kind == REPLY) {
        for (int i = 0; i < 12; i++) {
            struct request *r = &requests[i];
            if (!r->used || r->done || r->peer != p->id || r->id != reply_to) continue;
            r->reply = data; r->n = n; r->done = true;
            return;
        }
    } else if (kind == LINK_CLIP) { clip_set((char *)data, n); link_clips_received++; }
    else if (kind == LINK_RUN || kind == LINK_PUT || kind == LINK_GET) {
        for (int i = 0; i < MAX_JOBS; i++) {
            if (jobs[i].used) continue;
            jobs[i] = (struct job){ true, p->id, id, kind, data, n };
            if (task_spawn_protected("link job", do_job, i) > 0) return;
            jobs[i].used = false;
            break;
        }
        u8 *busy = kmalloc(32);
        if (busy) { memcpy(busy, "\1that computer is busy", 22); send_message(p->id, REPLY, id, busy, 22); }
    }
    kfree(data);
}
static void got_piece(struct peer *p, const struct inner *h, const u8 *data, u32 n) {
    struct inner ack = { .kind = ACK, .id = h->id };
    for (int i = 0; i < 16; i++)
        if (p->finished[i] == h->id) { ack.offset = h->total; send_sealed(p, &ack, NULL, 0); return; }
    struct incoming *in = NULL, *empty = NULL;
    for (int i = 0; i < 8; i++) {
        if (incoming[i].used && incoming[i].peer == p->id && incoming[i].id == h->id) in = &incoming[i];
        if (!incoming[i].used) empty = &incoming[i];
    }
    if (!in) {                                  /* no room, or no memory: they will try again */
        if (!empty || h->offset || !h->id || !h->total || h->total > MAX_MESSAGE) return;
        u8 *m = kmalloc(h->total + 1);
        if (!m) return;
        in = empty;
        *in = (struct incoming){ true, p->id, h->id, h->kind, h->reply_to, m, h->total, 0, ticks };
    }
    if (h->offset == in->got && n && n <= in->n - in->got) {
        memcpy(in->data + in->got, data, n);
        in->got += n;
        in->last = ticks;
    }
    ack.offset = in->got;
    send_sealed(p, &ack, NULL, 0);
    if (in->got < in->n) return;
    p->finished[p->finished_at++ % 16] = in->id;
    in->data[in->n] = 0;
    in->used = false;
    deliver(p, in->id, in->kind, in->reply_to, in->data, in->n);
}
static void got_ack(struct peer *p, const struct inner *h) {
    for (int i = 0; i < 16; i++) {
        struct outgoing *o = &outgoing[i];
        if (!o->used || o->peer != p->id || o->id != h->id || h->offset <= o->confirmed || h->offset > o->n) continue;
        o->confirmed = h->offset;
        o->tries = 0;
        if (o->confirmed == o->n) { kfree(o->data); o->used = false; }
        else send_piece(o);
    }
}
static void forget(struct peer *p) {
    if (p->trusted) {
        int i = 0;
        while (i < past_n && memcmp(past[i].hello, p->hello, 16)) i++;
        if (i < 32) {                           /* it never gets fuller: see every_tick */
            memcpy(past[i].hello, p->hello, 16);
            past[i].received = p->received;
            if (i == past_n) past_n++;
        }
    }
    for (int i = 0; i < 16; i++) if (outgoing[i].used && outgoing[i].peer == p->id) { kfree(outgoing[i].data); outgoing[i].used = false; }
    for (int i = 0; i < 8; i++) if (incoming[i].used && incoming[i].peer == p->id) { kfree(incoming[i].data); incoming[i].used = false; }
    for (int i = 0; i < 12; i++) if (requests[i].used && !requests[i].done && requests[i].peer == p->id) requests[i].failed = true;
    memset(p, 0, sizeof *p);
}
static void got_hello(const u8 *mac, const u8 *hello) {
    struct peer *spot = NULL;
    if (!memcmp(hello, my_hello, 16)) return;
    for (int i = 0; i < MAX_PEERS; i++) {
        struct peer *p = &peers[i];
        if (p->id && !memcmp(p->hello, hello, 16) && !memcmp(p->mac, mac, 6)) {
            if (!p->trusted) { p->last_seen = ticks; ping(p); }
            return;
        }
        /* A free spot is best, else the stranger we heard from longest ago. A
         * trusted computer is never pushed out by a stranger. */
        if (p->trusted) continue;
        if (!spot || (spot->id && (!p->id || p->last_seen < spot->last_seen))) spot = p;
    }
    if (!spot) return;
    forget(spot);
    static u32 next_peer = 1;
    spot->id = next_peer++;
    spot->last_seen = ticks;
    memcpy(spot->mac, mac, 6);
    memcpy(spot->hello, hello, 16);
    for (int i = 0; i < past_n; i++) if (!memcmp(past[i].hello, hello, 16)) spot->received = past[i].received;
    u8 mix[13 + 32] = "chiral link 1";          /* sender's number, then receiver's */
    memcpy(mix + 13, my_hello, 16); memcpy(mix + 29, hello, 16);
    hmac(settings.link_key, mix, sizeof mix, spot->send_key);
    memcpy(mix + 13, hello, 16); memcpy(mix + 29, my_hello, 16);
    hmac(settings.link_key, mix, sizeof mix, spot->receive_key);
    say_hello();                                /* so that they need not wait for our next one */
    ping(spot);
}
static void got_packet(u8 *p, size_t n) {
    struct wire *w = (struct wire *)p;
    if (n < 34 || w->ether_type[0] != 0x88 || w->ether_type[1] != 0xB5) return;
    if (w->magic[0] != 'C' || w->magic[1] != 'L' || w->version != 1) return;
    if (!w->sealed) { got_hello(w->from, p + 18); return; }
    if (n < sizeof *w || w->length < sizeof(struct inner) || sizeof *w + w->length + 16u > n) return;
    for (int i = 0; i < MAX_PEERS; i++) {
        struct peer *q = &peers[i];
        if (!q->id || memcmp(q->mac, w->from, 6) || memcmp(q->hello, w->session, 8)) continue;
        u8 nonce[12] = {0}, *body = p + sizeof *w;
        memcpy(nonce, &w->number, 8);
        if (w->number <= q->received) return;                                       /* a replay */
        if (!unseal(q->receive_key, nonce, w, sizeof *w, body, w->length)) return;  /* forged, damaged, or another code */
        q->received = w->number;
        q->last_seen = ticks;
        struct inner h;
        memcpy(&h, body, sizeof h);
        const u8 *data = body + sizeof h;
        u32 length = w->length - sizeof h;
        if (!q->trusted) {
            q->trusted = true;
            for (int j = 0; j < MAX_PEERS; j++)         /* it restarted: drop who it was before */
                if (j != i && peers[j].id && !memcmp(peers[j].mac, q->mac, 6)) forget(&peers[j]);
            ping(q);
        }
        if (h.kind == PING && length == 24) {
            memcpy(q->name, data, 16); q->name[15] = 0;
            memcpy(q->arch, data + 16, 8); q->arch[7] = 0;
            for (char *c = q->name; *c; c++) if (*c <= 32 || *c > 126) *c = '?';
        }
        else if (h.kind == ACK) got_ack(q, &h);
        else if (h.kind >= LINK_RUN && h.kind <= REPLY) got_piece(q, &h, data, length);
        return;
    }
}

/* Pick a new random number, which ends every session we had. */
static void begin_again(void) {
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].id) forget(&peers[i]);
    past_n = 0;
    sent = 0;
    random_bytes(my_hello, 16);
}

/* --- The task that keeps it all going, only while Link is on --------------- */
static bool every_tick(void) {
    static u64 next_hello;
    bool busy = false;
    if (past_n > 32 - MAX_PEERS) begin_again();  /* before we run out of room to remember */
    if (ticks >= next_hello) {
        next_hello = ticks + HZ;
        say_hello();
        for (int i = 0; i < MAX_PEERS; i++) {
            if (peers[i].id && ticks - peers[i].last_seen > GONE_AFTER) forget(&peers[i]);
            if (peers[i].trusted) ping(&peers[i]);
        }
        for (int i = 0; i < 8; i++)
            if (incoming[i].used && ticks - incoming[i].last > 2 * GONE_AFTER) { kfree(incoming[i].data); incoming[i].used = false; }
    }
    for (int i = 0; i < 16; i++) {
        struct outgoing *o = &outgoing[i];
        if (!o->used) continue;
        busy = true;
        if (ticks < o->next_try) continue;
        if (++o->tries <= 40) { send_piece(o); continue; }
        for (int r = 0; r < 12; r++) if (requests[r].used && requests[r].id == o->id) requests[r].failed = true;
        kfree(o->data);
        o->used = false;
    }
    for (int i = 0; i < 8; i++) busy |= incoming[i].used;
    return busy;
}
static bool waiting(void) {
    bool any = false;
    for (int i = 0; i < 12; i++) any |= requests[i].used;
    for (int i = 0; i < MAX_JOBS; i++) any |= jobs[i].used;
    return any;
}
static void link_task(int unused) {
    (void)unused;
    while (on) {
        size_t n;
        for (int i = 0; i < 64 && (n = net_receive(packet)); i++) {
            u64 f = lock();
            if (n > 14 && packet[12] == 0x88) got_packet(packet, n); else inet_packet(packet, n);
            unlock(f);
        }
        u64 f = lock();
        bool busy = every_tick();
        unlock(f);
        if (busy) cpu_yield(); else task_sleep(waiting() ? 1 : 2);
    }
    u64 f = lock();
    for (int i = 0; i < MAX_PEERS; i++) if (peers[i].id) forget(&peers[i]);
    running = false;
    unlock(f);
}
static const char *start(void) {
    if (!settings.has_key) return "first set a code: link key";
    if (!net_open()) return "no network card that we have a driver for";
    while (running && !on) task_sleep(1);       /* the last one is still saying goodbye */
    if (running) return NULL;
    if (!settings.link_name[0])
        ksnprintf(settings.link_name, 16, "%s-%02x%02x", !strcmp(ARCH_NAME, "arm64") ? "arm" : "pc", net_mac[4], net_mac[5]);
    random_mix(net_mac, 6);
    u64 f = lock();
    begin_again();                              /* fresh every time: this is what defeats recordings */
    unlock(f);
    on = running = true;
    if (task_spawn_protected("link", link_task, 0) < 0) { on = running = false; return "too many tasks"; }
    return NULL;
}
static void stop(void) { on = false; while (running) task_sleep(1); }
bool link_is_on(void) { return on; }
const char *link_turn(bool yes) {
    const char *e = NULL;
    if (yes) e = start(); else stop();
    if (!e) { settings.link_on = yes; settings_save(); }
    return e;
}
void link_init(void) { if (settings.link_on) start(); }

/* --- What the rest of the system uses -------------------------------------- */
int link_peers(struct link_peer *out, int max) {
    int n = 0;
    u64 f = lock();
    for (int i = 0; i < MAX_PEERS; i++) {
        if (!peers[i].trusted || !peers[i].name[0]) continue;
        if (n < max) { out[n].id = peers[i].id; memcpy(out[n].name, peers[i].name, 16); memcpy(out[n].arch, peers[i].arch, 8); }
        n++;
    }
    unlock(f);
    return n;
}
const char *link_request(u32 peer, int kind, const void *data, size_t n, u8 **out, size_t *out_n) {
    struct request *r = NULL;
    u8 *copy = kmalloc(n);
    if (!copy) return "out of memory";
    memcpy(copy, data, n);
    u64 f = lock();
    for (int i = 0; i < 12 && !r; i++) if (!requests[i].used) r = &requests[i];
    if (r) *r = (struct request){ .used = true, .peer = peer };
    if (r) r->id = send_message(peer, kind, 0, copy, n); else kfree(copy);
    unlock(f);
    if (!r) return "too many requests at once";
    const char *e = r->id ? NULL : "that computer is gone, or Link is too busy";
    while (!e && !r->done) {
        if (r->failed) e = "that computer went away";
        else if (key_cancel()) e = "stopped waiting (it may still finish there)";
        else task_sleep(1);
    }
    f = lock();
    u8 *got = r->reply; size_t got_n = r->n;
    if (r->done) e = NULL;
    r->used = false;
    unlock(f);
    if (e) return e;
    if (got[0]) {                               /* the other side says no, and why */
        static char why[80];
        strlcpy(why, (char *)got + 1, sizeof why);
        kfree(got);
        return why;
    }
    memmove(got, got + 1, got_n);               /* includes the extra 0 at the end */
    *out = got; *out_n = got_n - 1;
    return NULL;
}
void link_clip(const char *text, size_t n) {
    struct link_peer p[MAX_PEERS];
    int count = link_peers(p, MAX_PEERS);
    for (int i = 0; i < count && n; i++) {
        u8 *copy = kmalloc(n);
        if (copy) { memcpy(copy, text, n); send_message(p[i].id, LINK_CLIP, 0, copy, n); }
    }
}

/* --- Commands -------------------------------------------------------------- */
static u32 find(const char *what, const char *name) {
    struct link_peer p[MAX_PEERS];
    int n = link_peers(p, MAX_PEERS);
    for (int i = 0; i < n; i++) if (!strcmp(p[i].name, name)) return p[i].id;
    error(what, !on ? "Link is off (try: link on)" : !*name ? "say which computer (try: link)" : "no linked computer has that name (try: link)");
    return 0;
}
void link_remote(char *line) {
    char *command = split(line);
    if (!*command) { error("@", "say what to run, like @NAME ls"); return; }
    struct link_peer p[MAX_PEERS];
    int n = link_peers(p, MAX_PEERS);
    bool all = !strcmp(line, "all");
    if (!all || !n) { u32 id = find("@", line); if (!id) return; p[0].id = id; n = 1; }
    for (int i = 0; i < n; i++) {
        u8 *out; size_t size;
        if (all) { set_color(LCYAN); kprintf("%s:\n", p[i].name); set_color(LGRAY); }
        const char *e = link_request(p[i].id, LINK_RUN, command, strlen(command), &out, &size);
        if (e) { error(all ? p[i].name : line, e); continue; }
        for (size_t k = 0; k < size; k++) putc(out[k] == '\n' || out[k] >= 32 ? out[k] : '.');
        kfree(out);
    }
}
const char *link_send_file(u32 peer, const char *file, bool replace) {
    fs_lock();
    struct file *f = fs_find(file);
    if (f && f->size > MAX_FILE_SIZE) { fs_unlock(); return "Link cannot send files over 32 KB yet"; }
    size_t name = f ? strlen(file) : 0, n = f ? 1 + name + 1 + f->size : 0;
    u8 *m = n ? kmalloc(n) : NULL;
    if (m) { m[0] = replace; memcpy(m + 1, file, name + 1); memcpy(m + 2 + name, fs_data(f), f->size); }
    fs_unlock();
    if (!m) return f ? "out of memory" : "no such file";
    u8 *out; size_t size;
    const char *e = link_request(peer, LINK_PUT, m, n, &out, &size);
    if (!e) kfree(out);
    kfree(m);
    return e;
}
static void cmd_send(char *file) {
    char *to = split(file), *force = split(to);
    if (!fs_find(file)) { error("send", "no such file"); return; }
    u32 id = find("send", to);
    if (!id) return;
    const char *e = link_send_file(id, file, *force == '!');
    if (e) error("send", e); else kprintf("Sent %s to %s\n", file, to);
}
static void cmd_get(char *file) {
    char *from = split(file), *force = split(from);
    if (!*file || strlen(file) >= MAX_NAME) { error("get", "say get FILE NAME"); return; }
    u32 id = find("get", from);
    if (!id) return;
    u8 *data; size_t n;
    const char *e = link_request(id, LINK_GET, file, strlen(file), &data, &n);
    if (e) { error("get", e); return; }
    fs_lock();
    struct file *f = fs_find(file);
    bool same = f && f->size == n && !memcmp(fs_data(f), data, n);
    if (f && !same && *force != '!') e = "you already have a different file with that name (add ! to replace it)";
    else if (!same) e = fs_write(file, data, n);
    fs_unlock();
    kfree(data);
    if (e) error("get", e); else kprintf("Got %s from %s\n", file, from);
}

static void set_code(char *a) {
    static const char letters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";  /* 32, none easily confused */
    char code[LINE_MAX_CODE + 1];
    int n = 0;
    if (*a) {                                   /* case, spaces and dashes do not matter */
        for (; *a; a++) {
            if (*a == ' ' || *a == '-') continue;
            if (n == LINE_MAX_CODE) break;
            code[n++] = *a >= 'a' && *a <= 'z' ? *a - 32 : *a;
        }
        code[n] = 0;
        if (n < 12) { error("link", "too short: use at least 12 letters and numbers"); return; }
    } else {
        if (!random_good()) {
            puts("Making a code needs randomness. Mash the keyboard until the bar is full:\n  ");
            for (int i = 0; !random_good(); i++) { int k = key_wait(); if (k == CTRL('c')) { putc('\n'); return; } if (i % 2) putc((char)0xDB); }
            putc('\n');
            task_sleep(HZ / 2);
            while (key_poll() >= 0) {}
        }
        u8 r[16];
        random_bytes(r, 16);
        for (n = 0; n < 16; n++) code[n] = letters[r[n] & 31];
        code[n] = 0;
        set_color(YELLOW);
        kprintf("  link key %c%c%c%c-%c%c%c%c-%c%c%c%c-%c%c%c%c\n", code[0], code[1], code[2], code[3], code[4], code[5], code[6], code[7],
                code[8], code[9], code[10], code[11], code[12], code[13], code[14], code[15]);
        set_color(LGRAY);
        puts("Type exactly that on your other computers. Anyone with this code can control\nthem, so keep it to yourself.\n");
    }
    bool was_on = on;
    if (was_on) stop();
    key_from_code(code, settings.link_key);
    memset(code, 0, sizeof code);
    settings.has_key = 1;
    settings_save();
    const char *e = was_on ? start() : NULL;
    if (e) error("link", e); else puts(was_on ? "Code saved.\n" : "Code saved. Now: link on\n");
}
static void cmd_link(char *a) {
    char *arg = split(a);
    if (!strcmp(a, "on")) {
        const char *e = start();
        if (e) { error("link", e); return; }
        settings.link_on = 1;
        settings_save();
        kprintf("Link is on. This computer is called %s\n", settings.link_name);
    } else if (!strcmp(a, "off")) {
        stop();
        settings.link_on = 0;
        settings_save();
        puts("Link is off\n");
    } else if (!strcmp(a, "key")) set_code(arg);
    else if (!strcmp(a, "name")) {
        split(arg);
        if (!*arg || strlen(arg) > 15 || !strcmp(arg, "all")) { error("link", "give a name of 1 to 15 characters"); return; }
        u64 f = lock();
        strlcpy(settings.link_name, arg, 16);
        unlock(f);
        settings_save();
        kprintf("This computer is now called %s\n", settings.link_name);
    } else if (*a) error("link", "say link, or link on|off|key|name");
    else if (!on) puts(settings.has_key ? "Link is off (link on starts it)\n" : "Link is off. To start: link key, then link on\n");
    else {
        struct link_peer p[MAX_PEERS];
        int n = link_peers(p, MAX_PEERS), strangers = 0;
        for (int i = 0; i < MAX_PEERS; i++) strangers += peers[i].id && !peers[i].trusted;
        kprintf("This computer: %s (%s)\n", settings.link_name, ARCH_NAME);
        for (int i = 0; i < n; i++) kprintf("  linked with %s (%s)\n", p[i].name, p[i].arch);
        if (!n) puts("  nobody linked yet\n");
        if (strangers) kprintf("  %d nearby with a different code\n", strangers);
    }
}
LOCAL_COMMAND(link, "link [on|off|key|name]", "connect to your other computers", cmd_link);
LOCAL_COMMAND(send, "send FILE NAME",         "give a file to a linked computer", cmd_send);
LOCAL_COMMAND(get,  "get FILE NAME",          "take a file from a linked computer", cmd_get);
