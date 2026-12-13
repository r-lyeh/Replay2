// net.c: see net.h. The model is Replay's (runtime/net.lua, players.lua), with one difference: the host sends one
// numbered state of everything tagged, not one a scope; the others send it their own.
#include "net.h"
#include "rmath.h"
#include "review.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ---- MessagePack --------------------------------------------------------------------------------------------

static void mp__need(mpbuf *b, int n) {
    if (b->n + n <= b->cap) return;
    while (b->cap < b->n + n) b->cap = b->cap ? b->cap * 2 : 256;
    b->p = realloc(b->p, (size_t)b->cap);
}
static void mp__put(mpbuf *b, const void *p, int n) { mp__need(b, n); memcpy(b->p + b->n, p, (size_t)n); b->n += n; }
static void mp__byte(mpbuf *b, int c) { mp__need(b, 1); b->p[b->n++] = (uint8_t)c; }
static void mp__be(mpbuf *b, uint64_t v, int bytes) { while (bytes--) mp__byte(b, (int)(v >> (bytes * 8)) & 255); }
static void mp__len(mpbuf *b, int n, int fix, int most, int c16) {   // (a list's, a map's)
    if (n <= most) mp__byte(b, fix | n);
    else if (n < 65536) { mp__byte(b, c16); mp__be(b, (uint64_t)n, 2); }
    else { mp__byte(b, c16 + 1); mp__be(b, (uint64_t)n, 4); }
}
static void mp__str(mpbuf *b, const char *s) {
    int n = (int)strlen(s);
    if (n < 32) mp__byte(b, 0xa0 | n);
    else if (n < 256) { mp__byte(b, 0xd9); mp__byte(b, n); }
    else if (n < 65536) { mp__byte(b, 0xda); mp__be(b, (uint64_t)n, 2); }
    else { mp__byte(b, 0xdb); mp__be(b, (uint64_t)n, 4); }
    mp__put(b, s, n);
}
static void mp__num(mpbuf *b, double d) {
    if (d == floor(d) && fabs(d) < 4e9 && !(d == 0 && signbit(d))) {
        int64_t i = (int64_t)d;
        if (i >= 0) {
            if (i < 128) mp__byte(b, (int)i);
            else if (i < 256) { mp__byte(b, 0xcc); mp__byte(b, (int)i); }
            else if (i < 65536) { mp__byte(b, 0xcd); mp__be(b, (uint64_t)i, 2); }
            else { mp__byte(b, 0xce); mp__be(b, (uint64_t)i, 4); }
        } else if (i >= -32) mp__byte(b, (int)(i & 255));
        else if (i >= -32768) { mp__byte(b, 0xd1); mp__be(b, (uint64_t)i, 2); }
        else { mp__byte(b, 0xd3); mp__be(b, (uint64_t)i, 8); }
        return;
    }
    float f = (float)d;
    uint64_t u;
    uint32_t v;
    if ((double)f == d) { memcpy(&v, &f, 4); mp__byte(b, 0xca); mp__be(b, v, 4); }
    else { memcpy(&u, &d, 8); mp__byte(b, 0xcb); mp__be(b, u, 8); }
}
void mp_write(mpbuf *b, const value *v) {
    switch (v->kind) {
    case V_NULL: mp__byte(b, 0xc0); break;
    case V_BOOL: mp__byte(b, v->b ? 0xc3 : 0xc2); break;
    case V_NUM: mp__num(b, v->n); break;
    case V_STR: mp__str(b, v->s ? v->s : ""); break;
    case V_LIST: mp__len(b, v->count, 0x90, 15, 0xdc); for (int i = 0; i < v->count; i++) mp_write(b, &v->items[i]); break;
    case V_OBJ: mp__len(b, v->count, 0x80, 15, 0xde); for (int i = 0; i < v->count; i++) { mp__str(b, v->keys[i]); mp_write(b, &v->items[i]); } break;
    }
}
typedef struct mp__in { const uint8_t *p; int n, at; bool bad; } mp__in;
static uint64_t mp__get(mp__in *r, int bytes) {
    if (r->bad || r->n - r->at < bytes) { r->bad = true; return 0; }
    uint64_t v = 0;
    while (bytes--) v = v << 8 | r->p[r->at++];
    return v;
}
static value mp__string(mp__in *r, uint64_t n) {
    if (r->bad || n > (uint64_t)(r->n - r->at)) { r->bad = true; return value_null(); }
    char *s = malloc((size_t)n + 1);
    memcpy(s, r->p + r->at, (size_t)n);
    s[n] = 0;
    r->at += (int)n;
    value v = value_str(s);
    free(s);
    return v;
}
static value mp__value(mp__in *r, int deep) {
    int c = (int)mp__get(r, 1);
    if (r->bad || deep > 32) { r->bad = true; return value_null(); }
    if (c < 0x80) return value_num(c);
    if (c >= 0xe0) return value_num((int8_t)c);
    uint64_t n = 0;
    int what = 0;                         // 1 a string, 2 a list, 3 a map
    if (c < 0x90) { n = c & 15; what = 3; }
    else if (c < 0xa0) { n = c & 15; what = 2; }
    else if (c < 0xc0) { n = c & 31; what = 1; }
    else switch (c) {
    case 0xc0: return value_null();
    case 0xc2: return value_bool(false);
    case 0xc3: return value_bool(true);
    case 0xca: { uint32_t u = (uint32_t)mp__get(r, 4); float f; memcpy(&f, &u, 4); return value_num(f); }
    case 0xcb: { uint64_t u = mp__get(r, 8); double d; memcpy(&d, &u, 8); return value_num(d); }
    case 0xcc: return value_num((double)mp__get(r, 1));
    case 0xcd: return value_num((double)mp__get(r, 2));
    case 0xce: return value_num((double)mp__get(r, 4));
    case 0xcf: return value_num((double)mp__get(r, 8));
    case 0xd0: return value_num((int8_t)mp__get(r, 1));
    case 0xd1: return value_num((int16_t)mp__get(r, 2));
    case 0xd2: return value_num((int32_t)mp__get(r, 4));
    case 0xd3: return value_num((double)(int64_t)mp__get(r, 8));
    case 0xd9: n = mp__get(r, 1); what = 1; break;
    case 0xda: n = mp__get(r, 2); what = 1; break;
    case 0xdb: n = mp__get(r, 4); what = 1; break;
    case 0xdc: n = mp__get(r, 2); what = 2; break;
    case 0xdd: n = mp__get(r, 4); what = 2; break;
    case 0xde: n = mp__get(r, 2); what = 3; break;
    case 0xdf: n = mp__get(r, 4); what = 3; break;
    default: r->bad = true; return value_null();
    }
    if (what == 1) return mp__string(r, n);
    if (n > (uint64_t)(r->n - r->at)) { r->bad = true; return value_null(); }   // (an item is a byte at least)
    value v = what == 2 ? value_list() : value_obj();
    for (uint64_t i = 0; i < n && !r->bad; i++) {
        value k = what == 3 ? mp__value(r, deep + 1) : value_null();
        if (what == 3 && k.kind != V_STR) r->bad = true;
        value x = r->bad ? value_null() : mp__value(r, deep + 1);
        if (r->bad) value_free(&x);
        else if (what == 2) value_push(&v, x);
        else value_set(&v, k.s, x);
        value_free(&k);
    }
    return v;
}
int mp_read(const uint8_t *p, int n, value *out) {
    mp__in r = { p, n, 0, n <= 0 };
    *out = r.bad ? value_null() : mp__value(&r, 0);
    if (r.bad) { value_free(out); return 0; }
    return r.at;
}
// a message is a list: its name, then what it says
static double at_num(const value *m, int i) {   // (NaN, infinities: 0: nobody's clock)
    double d = m->kind == V_LIST && i < m->count && m->items[i].kind == V_NUM ? m->items[i].n : 0;
    return d == d && fabs(d) < 1e15 ? d : 0;
}
static const char *at_str(const value *m, int i) { return m->kind == V_LIST && i < m->count && m->items[i].kind == V_STR ? m->items[i].s : ""; }
static const value *at_any(const value *m, int i, value_kind k) { return m->kind == V_LIST && i < m->count && m->items[i].kind == k ? &m->items[i] : NULL; }

// ---- the pretend network ----------------------------------------------------------------------------------------

typedef struct simmsg { int from, to, n; double at; unsigned order; uint8_t *p; } simmsg;
struct netsim { double now; unsigned seed, order; netsim_quality q; bool cut[NET_SEATS + 1]; simmsg *m; int n, cap; long long bytes; };
netsim *netsim_new(unsigned seed) { netsim *s = calloc(1, sizeof *s); s->seed = seed % 2147483647u ? seed % 2147483647u : 1; return s; }
void netsim_free(netsim *s) { if (!s) return; for (int i = 0; i < s->n; i++) free(s->m[i].p); free(s->m); free(s); }
void netsim_set(netsim *s, netsim_quality q) { s->q = q; }
void netsim_cut(netsim *s, int player, bool cut) { if (player > 0 && player <= NET_SEATS) s->cut[player] = cut; }
void netsim_advance(netsim *s, double dt) { s->now += dt; }
long long netsim_bytes(netsim *s) { return s->bytes; }
static double sim__rnd(netsim *s) { s->seed = (unsigned)((uint64_t)s->seed * 16807 % 2147483647u); return (s->seed - 1) / 2147483646.0; }   // (Park-Miller)
static void sim__send(netsim *s, int from, int to, const uint8_t *p, int n) {
    s->bytes += n;
    int copies = sim__rnd(s) < s->q.loss ? 0 : 1;
    if (sim__rnd(s) < s->q.dup) copies++;
    if (s->cut[from] || s->cut[to]) copies = 0;
    while (copies-- > 0) {
        if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 64; s->m = realloc(s->m, sizeof *s->m * (size_t)s->cap); }
        simmsg *m = &s->m[s->n++];
        *m = (simmsg){ from, to, n, s->now + s->q.latency + sim__rnd(s) * s->q.jitter, s->order++, malloc((size_t)n + 1) };
        memcpy(m->p, p, (size_t)n);
    }
}
static uint8_t *sim__recv(netsim *s, int to, int *from, int *n) {   // the earliest that got there (free it)
    int best = -1;
    for (int i = 0; i < s->n; i++)
        if (s->m[i].to == to && s->m[i].at <= s->now + 1e-9 && (best < 0 || s->m[i].at < s->m[best].at || (s->m[i].at == s->m[best].at && s->m[i].order < s->m[best].order))) best = i;
    if (best < 0) return NULL;
    simmsg m = s->m[best];
    s->m[best] = s->m[--s->n];
    *from = m.from; *n = m.n;
    return m.p;
}

// ---- UDP: a socket for IPv4, another for IPv6 --------------------------------------------------------------------------

typedef struct netaddr { uint32_t ip; uint16_t port; bool six; uint8_t a6[16]; } netaddr;   // (ip as a number: 127.0.0.1 is 0x7f000001; six: a6 instead)
static bool addr_same(const netaddr *a, const netaddr *b) { return a->six == b->six && (a->six ? !memcmp(a->a6, b->a6, 16) : a->ip == b->ip); }   // (the same computer's)
static bool addr_is(netaddr a, netaddr b) { return a.port == b.port && addr_same(&a, &b); }
static bool addr_none(const netaddr *a) { return !a->six && !a->ip; }
#if defined(_WIN32)
// (winsock's few, declared here: its header brings all of windows.h's names into the program's one unit)
#if defined(_MSC_VER)
#pragma comment(lib, "ws2_32.lib")
#endif
typedef uintptr_t udp_sock;
#define UDP_BAD (~(uintptr_t)0)
typedef struct udp__in { short family; unsigned short port; unsigned ip; char zero[8]; } udp__in;
typedef struct udp__info { int flags, family, type, proto; size_t len; char *name; udp__in *addr; struct udp__info *next; } udp__info;
#define UDP_API __declspec(dllimport)
UDP_API int __stdcall WSAStartup(unsigned short version, void *data);
UDP_API uintptr_t __stdcall socket(int family, int type, int proto);
UDP_API int __stdcall bind(uintptr_t s, const void *a, int n);
UDP_API int __stdcall connect(uintptr_t s, const void *a, int n);
UDP_API int __stdcall sendto(uintptr_t s, const char *p, int n, int flags, const void *a, int an);
UDP_API int __stdcall recvfrom(uintptr_t s, char *p, int n, int flags, void *a, int *an);
UDP_API int __stdcall getsockname(uintptr_t s, void *a, int *an);
UDP_API int __stdcall setsockopt(uintptr_t s, int level, int name, const char *v, int n);
UDP_API int __stdcall listen(uintptr_t s, int n);
UDP_API uintptr_t __stdcall accept(uintptr_t s, void *a, int *an);
UDP_API int __stdcall send(uintptr_t s, const char *p, int n, int flags);
UDP_API int __stdcall recv(uintptr_t s, char *p, int n, int flags);
UDP_API int __stdcall WSAGetLastError(void);
UDP_API int __stdcall ioctlsocket(uintptr_t s, long cmd, unsigned long *v);
UDP_API int __stdcall closesocket(uintptr_t s);
UDP_API int __stdcall getaddrinfo(const char *host, const char *port, const udp__info *hints, udp__info **out);
UDP_API void __stdcall freeaddrinfo(udp__info *);
#define UDP_LEVEL 0xffff
#define UDP_BROADCAST 0x20
#define UDP_FAMILY6 23
#define UDP_ONLY6 27
#define UDP_CLOSE closesocket
typedef int udp__len;
static bool udp__started(void) { static bool on; char data[1024]; if (!on) on = WSAStartup(0x0202, data) == 0; return on; }
static void udp__setup(udp_sock s) {
    unsigned long one = 1, zero = 0;
    ioctlsocket(s, (long)0x8004667e, &one);   // (FIONBIO: never waits)
    (void)zero;
}
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <errno.h>
int close(int);                           // (unistd.h: its names are taken here)
typedef int udp_sock;
#define UDP_BAD (-1)
typedef struct udp__in {
#if defined(__APPLE__)
    unsigned char len, family;
#else
    unsigned short family;
#endif
    unsigned short port; unsigned ip; char zero[8];
} udp__in;
#define UDP_LEVEL SOL_SOCKET
#define UDP_BROADCAST SO_BROADCAST
#define UDP_FAMILY6 AF_INET6
#define UDP_ONLY6 IPV6_V6ONLY
#define UDP_CLOSE close
typedef socklen_t udp__len;
static bool udp__started(void) { return true; }
static void udp__setup(udp_sock s) { int one = 1; ioctl(s, FIONBIO, &one); }
#endif
typedef struct udp__in6 {
#if defined(__APPLE__)
    unsigned char len, family;
#else
    unsigned short family;
#endif
    unsigned short port; unsigned flow; unsigned char a[16]; unsigned scope;
} udp__in6;
static udp__in6 udp__to6(netaddr a) {
    udp__in6 s;
    memset(&s, 0, sizeof s);
    s.family = UDP_FAMILY6; s.port = SDL_Swap16BE(a.port);
    memcpy(s.a, a.a6, 16);
    return s;
}
static udp__in udp__to(netaddr a) {
    udp__in s;
    memset(&s, 0, sizeof s);
    s.family = 2;                         // (AF_INET, everywhere)
    s.port = SDL_Swap16BE(a.port); s.ip = SDL_Swap32BE(a.ip);
    return s;
}
static udp_sock udp_open(int port) {      // port 0: any
    if (!udp__started()) return UDP_BAD;
    udp_sock s = socket(2, 2, 0);         // (AF_INET, SOCK_DGRAM)
    if (s == UDP_BAD) return UDP_BAD;
    udp__in a = udp__to((netaddr){ 0, (uint16_t)port });
    if (bind(s, (void *)&a, sizeof a) != 0) { UDP_CLOSE(s); return UDP_BAD; }
    int one = 1;
    setsockopt(s, UDP_LEVEL, UDP_BROADCAST, (const char *)&one, sizeof one);
    udp__setup(s);
    return s;
}
static udp_sock udp_open6(int port) {     // (UDP_BAD: no IPv6 here)
    if (!udp__started()) return UDP_BAD;
    udp_sock s = socket(UDP_FAMILY6, 2, 0);
    if (s == UDP_BAD) return UDP_BAD;
    int one = 1;
    setsockopt(s, 41, UDP_ONLY6, (const char *)&one, sizeof one);   // (IPPROTO_IPV6: the other socket has IPv4's)
    udp__in6 a = udp__to6((netaddr){ .port = (uint16_t)port, .six = true });
    if (bind(s, (void *)&a, sizeof a) != 0) { UDP_CLOSE(s); return UDP_BAD; }
    udp__setup(s);
    return s;
}
static void udp_send(udp_sock s, netaddr to, const uint8_t *p, int n) {
    if (to.six) { udp__in6 a = udp__to6(to); (void)!sendto(s, (const char *)p, (size_t)n, 0, (void *)&a, sizeof a); return; }
    udp__in a = udp__to(to); (void)!sendto(s, (const char *)p, (size_t)n, 0, (void *)&a, sizeof a); }
static int udp_recv(udp_sock s, netaddr *from, uint8_t *p, int cap) {   // -1: none waiting
    for (int k = 0; k < 64; k++) {
        udp__in a;
        udp__len an = sizeof a;
        int n = (int)recvfrom(s, (char *)p, (size_t)cap, 0, (void *)&a, &an);
        if (n >= 0) { *from = (netaddr){ SDL_Swap32BE(a.ip), SDL_Swap16BE(a.port) }; return n; }
#if !defined(_WIN32)
        break;
#endif                                    // (Windows says an earlier packet's port was closed, as an error here: the next one)
    }
    return -1;
}
static int udp_port(udp_sock s) { udp__in a; udp__len n = sizeof a; memset(&a, 0, sizeof a); getsockname(s, (void *)&a, &n); return SDL_Swap16BE(a.port); }
static int udp_recv6(udp_sock s, netaddr *from, uint8_t *p, int cap) {
    for (int k = 0; k < 64; k++) {
        udp__in6 a;
        udp__len an = sizeof a;
        int n = (int)recvfrom(s, (char *)p, (size_t)cap, 0, (void *)&a, &an);
        if (n >= 0) { *from = (netaddr){ .port = SDL_Swap16BE(a.port), .six = true }; memcpy(from->a6, a.a, 16); return n; }
#if !defined(_WIN32)
        break;
#endif
    }
    return -1;
}
static int udp_port6(udp_sock s) { udp__in6 a; udp__len n = sizeof a; memset(&a, 0, sizeof a); getsockname(s, (void *)&a, &n); return SDL_Swap16BE(a.port); }
static netaddr udp_localip6(void) {       // this computer's on the internet, if it has one (2000::/3; a home's own, fe80.. and fd.., are no use to others)
    netaddr to = { .port = 53, .six = true, .a6 = { 0x20, 0x01, 0x48, 0x60, 0x48, 0x60, [14] = 0x88, [15] = 0x88 } }, me = { 0 };
    udp_sock s = udp__started() ? socket(UDP_FAMILY6, 2, 0) : UDP_BAD;
    if (s == UDP_BAD) return me;
    udp__in6 a = udp__to6(to);
    if (connect(s, (void *)&a, sizeof a) == 0) { udp__len n = sizeof a; if (getsockname(s, (void *)&a, &n) == 0 && (a.a[0] & 0xe0) == 0x20) { me.six = true; memcpy(me.a6, a.a, 16); } }
    UDP_CLOSE(s);
    return me;
}
static uint32_t udp_localip(void) {       // this computer's on its network (the way out; nothing is sent)
    udp_sock s = udp__started() ? socket(2, 2, 0) : UDP_BAD;
    if (s == UDP_BAD) return 0;
    udp__in a = udp__to((netaddr){ 0x08080808, 53 });
    uint32_t ip = 0;
    if (connect(s, (void *)&a, sizeof a) == 0) { udp__len n = sizeof a; if (getsockname(s, (void *)&a, &n) == 0) ip = SDL_Swap32BE(a.ip); }
    UDP_CLOSE(s);
    return ip;
}
static bool udp_resolve(const char *host, netaddr *to) {   // a name's, or a number's: its IPv4 address, else its IPv6 one
    unsigned a, b, c, d;
    char more;
    *to = (netaddr){ 0 };
    if (SDL_sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &more) == 4 && a < 256 && b < 256 && c < 256 && d < 256) { to->ip = a << 24 | b << 16 | c << 8 | d; return true; }
    if (!udp__started()) return false;
#if defined(_WIN32)
    udp__info hints, *r = NULL;
    memset(&hints, 0, sizeof hints);
    if (getaddrinfo(host, NULL, &hints, &r) != 0 || !r) return false;
    for (udp__info *i = r; i; i = i->next) {
        int family = i->family;
        const void *in = i->addr;
#else
    struct addrinfo hints, *r = NULL;
    memset(&hints, 0, sizeof hints);
    if (getaddrinfo(host, NULL, &hints, &r) != 0 || !r) return false;
    for (struct addrinfo *i = r; i; i = i->ai_next) {
        int family = i->ai_family;
        const void *in = i->ai_addr;
#endif
        if (family == 2) { udp__in v; memcpy(&v, in, sizeof v); *to = (netaddr){ .ip = SDL_Swap32BE(v.ip) }; break; }
        if (family == UDP_FAMILY6 && !to->six) { udp__in6 v; memcpy(&v, in, sizeof v); to->six = true; memcpy(to->a6, v.a, 16); }
    }
    freeaddrinfo(r);
    return !addr_none(to);
}
static void udp_text(netaddr a, char *out, int cap) {
    if (!a.six) { SDL_snprintf(out, (size_t)cap, "%u.%u.%u.%u:%u", a.ip >> 24, a.ip >> 16 & 255, a.ip >> 8 & 255, a.ip & 255, a.port); return; }
    int at = -1, most = 1;                // (the longest run of zeros: "::")
    unsigned w[8];
    for (int i = 0; i < 8; i++) w[i] = (unsigned)a.a6[i * 2] << 8 | a.a6[i * 2 + 1];
    for (int i = 0; i < 8; i++) { int k = 0; while (i + k < 8 && !w[i + k]) k++; if (k > most) { most = k; at = i; } }
    int n = SDL_snprintf(out, (size_t)cap, "[");
    for (int i = 0; i < 8 && n < cap; i++) {
        if (i == at) { n += SDL_snprintf(out + n, (size_t)(cap - n), "::"); i += most - 1; continue; }
        n += SDL_snprintf(out + n, (size_t)(cap - n), "%s%x", i && i != at + most ? ":" : i && at < 0 ? ":" : "", w[i]);
    }
    if (n < cap) SDL_snprintf(out + n, (size_t)(cap - n), "]:%u", a.port);
}
static bool addr_split(const char *text, char *host, int cap, int *port) {   // "1.2.3.4:5", "name", "[2001:db8::1]:5", "2001:db8::1" -> the host, the port (0: none given)
    *port = 0;
    SDL_strlcpy(host, text, (size_t)cap);
    char *colon = strrchr(host, ':'), *end;
    if (*host == '[') {
        if (!(end = strchr(host, ']'))) return false;
        if (end[1] == ':') *port = SDL_atoi(end + 2); else if (end[1]) return false;
        *end = 0;
        memmove(host, host + 1, strlen(host));
    } else if (colon && strchr(host, ':') == colon) { *port = SDL_atoi(colon + 1); *colon = 0; if (*port < 1) return false; }   // (several colons: an IPv6 address alone)
    return *host && *port >= 0 && *port <= 65535;
}

// a pretend internet: computers behind home routers of each kind, for the tests (net.h)
typedef struct inetmap { int from, port, nto; netaddr dest, to[64]; } inetmap;   // (a router's opening: whose, its public port, who it was used to send to)
typedef struct inetbox { netaddr a, a6; int router; netaddr met[64]; int nmet; } inetbox;   // (a computer's socket: its own address; router -1: on the internet itself)
typedef struct inetpkt { int to; netaddr from; int n; uint8_t *p; } inetpkt;
struct netinet { inetbox b[64]; int nb; struct { uint32_t ip; int kind, step; bool six; inetmap m[256]; int nm, next; } r[8]; int nr; inetpkt *q; int nq, cap; };
netinet *netinet_new(void) { return calloc(1, sizeof(netinet)); }
void netinet_free(netinet *i) { if (!i) return; for (int k = 0; k < i->nq; k++) free(i->q[k].p); free(i->q); free(i); }
int netinet_router(netinet *i, int kind) { i->r[i->nr].ip = 0x05000001u + (uint32_t)i->nr * 256; i->r[i->nr].kind = kind; i->r[i->nr].next = 40000; i->r[i->nr].step = 7; return i->nr++; }
void netinet_makes(netinet *i, int router, int step, bool six) { i->r[router].step = step; i->r[router].six = six; }
static int inet_open(netinet *i, int router, int port) {
    int k = i->nb++;
    i->b[k] = (inetbox){ .a = { .ip = router < 0 ? 0x08000001u : 0xc0a80002u + (uint32_t)k, .port = (uint16_t)(port ? port : 50000 + k) }, .router = router };   // (on the internet itself: one computer, a port each)
    if (router >= 0 && i->r[router].six) { i->b[k].a6 = (netaddr){ .port = i->b[k].a.port, .six = true, .a6 = { 0x20, 0x01, 0x0d, 0xb8, [15] = (uint8_t)(k + 1) } }; }
    return k;
}
static void inet_give(netinet *i, int to, netaddr from, const uint8_t *p, int n) {
    if (i->nq == i->cap) { i->cap = i->cap ? i->cap * 2 : 64; i->q = realloc(i->q, sizeof *i->q * (size_t)i->cap); }
    i->q[i->nq] = (inetpkt){ to, from, n, malloc((size_t)n + 1) };
    memcpy(i->q[i->nq++].p, p, (size_t)n);
}
static void inet_send(netinet *i, int me, netaddr to, const uint8_t *p, int n) {
    inetbox *b = &i->b[me];
    netaddr from = b->a;
    if (to.six) {                         // (IPv6: nobody's address is changed, but a home's router only lets in who was sent to)
        if (!b->a6.six) return;
        bool had = false;
        for (int k = 0; k < b->nmet; k++) had = had || addr_is(b->met[k], to);
        if (!had && b->nmet < 64) b->met[b->nmet++] = to;
        for (int k = 0; k < i->nb; k++) if (i->b[k].a6.six && addr_is(i->b[k].a6, to)) for (int j = 0; j < i->b[k].nmet; j++) if (addr_is(i->b[k].met[j], b->a6)) { inet_give(i, k, b->a6, p, n); break; }
        return;
    }
    if (to.ip >> 16 == 0xc0a8) {          // (a home's own address: only from that home)
        for (int k = 0; k < i->nb; k++) if (i->b[k].router == b->router && b->router >= 0 && addr_is(i->b[k].a, to)) inet_give(i, k, from, p, n);
        return;
    }
    if (b->router >= 0) {                 // out through its router: an opening, a new one for each it's sent to if it's a symmetric one
        inetmap *m = NULL;
        int R = b->router, kind = i->r[R].kind;
        for (int k = 0; k < i->r[R].nm; k++) if (i->r[R].m[k].from == me && (kind != NAT_SYMMETRIC || addr_is(i->r[R].m[k].dest, to))) m = &i->r[R].m[k];
        if (!m) { if (i->r[R].nm == 256) return; m = &i->r[R].m[i->r[R].nm++]; memset(m, 0, sizeof *m); m->from = me; m->dest = to; m->port = i->r[R].next; i->r[R].next = i->r[R].step ? i->r[R].next + i->r[R].step : 20000 + (i->r[R].next * 7919 + 4243) % 40000; }   // (step 0: any port)
        bool known = false;
        for (int k = 0; k < m->nto; k++) known = known || addr_is(m->to[k], to);
        if (!known && m->nto < 64) m->to[m->nto++] = to;
        from = (netaddr){ i->r[R].ip, (uint16_t)m->port };
    }
    for (int k = 0; k < i->nb; k++) if (i->b[k].router < 0 && addr_is(i->b[k].a, to)) { inet_give(i, k, from, p, n); return; }
    for (int R = 0; R < i->nr; R++) {     // in through a router: only by an opening, and from whom its kind lets in
        if (i->r[R].ip != to.ip || R == b->router) continue;
        for (int k = 0; k < i->r[R].nm; k++) {
            inetmap *m = &i->r[R].m[k];
            if (m->port != to.port) continue;
            bool in = i->r[R].kind == NAT_FULL;
            for (int j = 0; j < m->nto && !in; j++) in = m->to[j].ip == from.ip && (i->r[R].kind == NAT_RESTRICTED || m->to[j].port == from.port);
            if (in) inet_give(i, m->from, from, p, n);
        }
    }
}
static int inet_recv(netinet *i, int me, netaddr *from, uint8_t *p, int cap) {
    for (int k = 0; k < i->nq; k++) if (i->q[k].to == me) {
        inetpkt q = i->q[k];
        memmove(i->q + k, i->q + k + 1, sizeof *i->q * (size_t)(--i->nq - k));
        int n = SDL_min(q.n, cap);
        memcpy(p, q.p, (size_t)n);
        free(q.p);
        *from = q.from;
        return n;
    }
    return -1;
}
// a socket, there or here
typedef struct netsock { udp_sock s, s6; netinet *i; int box; } netsock;   // (s6: IPv6's, at the same port if it's free)
static bool sock_open(netsock *k, netinet *i, int router, int port) {
    *k = (netsock){ UDP_BAD, UDP_BAD, i, -1 };
    if (i) { k->box = inet_open(i, router, port); return true; }
    k->s = udp_open(port);
    if (k->s == UDP_BAD) return false;
    k->s6 = udp_open6(udp_port(k->s));
    if (k->s6 == UDP_BAD) k->s6 = udp_open6(0);
    return true;
}
static void sock_close(netsock *k) { if (!k->i && k->s != UDP_BAD) UDP_CLOSE(k->s); if (!k->i && k->s6 != UDP_BAD) UDP_CLOSE(k->s6); k->s = k->s6 = UDP_BAD; }
static void sock_send(netsock *k, netaddr to, const uint8_t *p, int n) {
    if (k->i) inet_send(k->i, k->box, to, p, n);
    else if (!to.six) udp_send(k->s, to, p, n);
    else if (k->s6 != UDP_BAD) udp_send(k->s6, to, p, n);
}
static int sock_recv(netsock *k, netaddr *from, uint8_t *p, int cap) {
    if (k->i) return inet_recv(k->i, k->box, from, p, cap);
    int n = udp_recv(k->s, from, p, cap);
    return n >= 0 || k->s6 == UDP_BAD ? n : udp_recv6(k->s6, from, p, cap);
}
static netaddr sock_local(netsock *k) { return k->i ? k->i->b[k->box].a : (netaddr){ udp_localip(), (uint16_t)udp_port(k->s) }; }
static netaddr sock_local6(netsock *k) {  // (none: no IPv6 on the internet)
    if (k->i) return k->i->b[k->box].a6;
    netaddr a = k->s6 == UDP_BAD ? (netaddr){ 0 } : udp_localip6();
    if (a.six) a.port = (uint16_t)udp_port6(k->s6);
    return a;
}

// TCP, this computer's
static bool tcp__later(void) {            // (an error that's only "not now")
#if defined(_WIN32)
    int e = WSAGetLastError();
    return e == 10035;                    // (WSAEWOULDBLOCK)
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}
intptr_t tcp_listen(int *port) {
    udp_sock s = udp__started() ? socket(2, 1, 0) : UDP_BAD;   // (AF_INET, SOCK_STREAM)
    if (s == UDP_BAD) return TCP_NONE;
    udp__in a = udp__to((netaddr){ 0x7f000001, 0 });
    if (bind(s, (void *)&a, sizeof a) != 0 || listen(s, 4) != 0) { UDP_CLOSE(s); return TCP_NONE; }
    udp__setup(s);
    *port = udp_port(s);
    return (intptr_t)s;
}
intptr_t tcp_accept(intptr_t l) {
    udp_sock s = accept((udp_sock)l, NULL, NULL);
    if (s == UDP_BAD) return TCP_NONE;
    udp__setup(s);
    return (intptr_t)s;
}
intptr_t tcp_connect(int port) {
    udp_sock s = udp__started() ? socket(2, 1, 0) : UDP_BAD;
    if (s == UDP_BAD) return TCP_NONE;
    udp__in a = udp__to((netaddr){ 0x7f000001, (uint16_t)port });
    if (connect(s, (void *)&a, sizeof a) != 0) { UDP_CLOSE(s); return TCP_NONE; }
    udp__setup(s);
    return (intptr_t)s;
}
#if defined(MSG_NOSIGNAL)
#define TCP__QUIET MSG_NOSIGNAL           // (the other end gone: an error here, not a signal)
#else
#define TCP__QUIET 0
#endif
int tcp_send(intptr_t s, const void *p, int n) { int k = (int)send((udp_sock)s, p, n, TCP__QUIET); return k >= 0 ? k : tcp__later() ? 0 : -1; }
int tcp_recv(intptr_t s, void *p, int cap) { int k = (int)recv((udp_sock)s, p, cap, 0); return k > 0 ? k : k == 0 ? -1 : tcp__later() ? 0 : -1; }
void tcp_close(intptr_t s) { if (s != TCP_NONE) UDP_CLOSE((udp_sock)s); }
#undef TCP__QUIET

// ---- the home router asked to open our port: PCP, else NAT-PMP, else UPnP (after Replay's runtime/portmap.lua) ----------
// A step a call, never waiting. Only the router is believed: what comes from its address, about itself.

typedef struct netmap {
    int port;                             // ours, UDP
    uint32_t me, gw;
    int pmp_port; netaddr ssdp;           // (the tests': others)
    uint8_t nonce[12];
    udp_sock s;
    int how, tries; Uint64 next, t0;      // 1 PCP, 2 NAT-PMP, 3 UPnP; 0: nobody opened it (why)
    netaddr got; bool open; Uint64 renew;
    char why[200];
    uint32_t pmp_ip, pmp_life; int pmp_port_got;
    int phase, ext, conflicts; uint32_t lease;   // (UPnP: 0 looked for, 1 its description, 2 add, 3 its address, 4 done)
    uint16_t up_port; char path[256], type[2][96], ctl[2][256]; int ns, si;
    intptr_t h; Uint64 h0; char *out, *in; int nout, sent, nin;
} netmap;
static const char *const MAP_HOW[] = { "", "PCP", "NAT-PMP", "UPnP" };

static bool ip_private(uint32_t ip) {     // (nobody on the internet can reach it)
    int a = (int)(ip >> 24), b = (int)(ip >> 16 & 255);
    return a == 10 || a == 127 || a == 0 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168) || (a == 100 && b >= 64 && b <= 127) || (a == 169 && b == 254);
}
static uint32_t udp_gateway(void) {       // the home router's address
#if defined(_WIN32)
    uint32_t row[14] = { 0 }, ip = 0;
    SDL_SharedObject *so = SDL_LoadObject("iphlpapi.dll");
    unsigned long (__stdcall *best)(uint32_t, uint32_t, void *) = so ? (unsigned long (__stdcall *)(uint32_t, uint32_t, void *))SDL_LoadFunction(so, "GetBestRoute") : NULL;
    if (best && best(0x08080808u, 0, row) == 0) ip = SDL_Swap32BE(row[3]);   // (MIB_IPFORWARDROW: the next hop)
    if (so) SDL_UnloadObject(so);
    if (ip) return ip;
#elif defined(__linux__)
    size_t n;
    char *t = SDL_LoadFile("/proc/net/route", &n);
    uint32_t ip = 0;
    for (char *l = t ? strchr(t, '\n') : NULL; l && !ip; l = strchr(l + 1, '\n')) {
        char dev[32]; unsigned dest = 1, gw = 0;
        if (SDL_sscanf(l + 1, "%31s %x %x", dev, &dest, &gw) == 3 && dest == 0) ip = SDL_Swap32BE(gw);
    }
    SDL_free(t);
    if (ip) return ip;
#endif
    uint32_t me = udp_localip();
    return me ? (me & 0xffffff00u) | 1 : 0;   // (a guess: most home routers)
}
static void map__16(uint8_t *p, int v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void map__32(uint8_t *p, uint32_t v) { map__16(p, (int)(v >> 16)); map__16(p + 2, (int)(v & 0xffff)); }
static uint32_t map__at(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }
enum { MAP_LIFE = 3600 };

static netmap *map_new(int port) {
    netmap *m = calloc(1, sizeof *m);
    m->port = port; m->me = udp_localip(); m->gw = udp_gateway(); m->pmp_port = 5351; m->ssdp = (netaddr){ 0xeffffffau, 1900 };
    for (int i = 0; i < 12; i++) m->nonce[i] = (uint8_t)SDL_rand(256);
    m->s = udp_open(0); m->h = TCP_NONE; m->how = 1;
    return m;
}
static void map__next(netmap *m, const char *why) {   // this way didn't work: the next one
    size_t n = strlen(m->why);
    SDL_snprintf(m->why + n, sizeof m->why - n, "%s%s: %s", n ? "; " : "", MAP_HOW[m->how], why);
    m->how = m->how < 3 ? m->how + 1 : 0;
    m->tries = 0; m->next = 0; m->phase = 0; m->t0 = SDL_GetTicks();
}
static void map__got(netmap *m, uint32_t ip, int port, uint32_t life) {
    m->got = (netaddr){ ip, (uint16_t)port };
    m->open = true; m->why[0] = 0; m->tries = 0;
    m->renew = life ? SDL_GetTicks() + (Uint64)SDL_clamp(life, 60u, 86400u) * 500 : UINT64_MAX;   // (halfway through its lease)
}
static void map__ask(netmap *m, uint32_t life) {
    uint8_t d[60] = { 0 };
    netaddr to = { m->gw, (uint16_t)m->pmp_port };
    int want = m->open ? m->got.port : m->port;
    if (m->how == 1) {
        d[0] = 2; d[1] = 1; map__32(d + 4, life);
        d[18] = d[19] = 255; map__32(d + 20, m->me);
        memcpy(d + 24, m->nonce, 12); d[36] = 17; map__16(d + 40, m->port); map__16(d + 42, want); d[54] = d[55] = 255;
        udp_send(m->s, to, d, 60);
    } else {
        if (life) udp_send(m->s, to, d, 2);   // (its public address)
        d[1] = 1; map__16(d + 4, m->port); map__16(d + 6, life ? want : 0); map__32(d + 8, life);
        udp_send(m->s, to, d, 12);
    }
}
static void map__pmp(netmap *m, Uint64 now) {
    uint8_t d[1100];
    netaddr from;
    for (int n; (n = udp_recv(m->s, &from, d, sizeof d)) >= 0; ) {
        if (from.ip != m->gw) continue;
        if (m->how == 1 && n >= 60 && d[0] == 2 && d[1] == 0x81 && !memcmp(d + 24, m->nonce, 12)) {
            if (d[3]) { map__next(m, "refused"); return; }
            map__got(m, map__at(d + 56, 4), (int)map__at(d + 42, 2), map__at(d + 4, 4));
            return;
        }
        if (m->how == 1 && n >= 2 && d[0] == 0) { map__next(m, "not spoken"); return; }   // (a NAT-PMP router)
        if (m->how == 2 && n >= 12 && d[0] == 0 && d[1] == 128 && !map__at(d + 2, 2)) m->pmp_ip = map__at(d + 8, 4);
        if (m->how == 2 && n >= 16 && d[0] == 0 && d[1] == 129) {
            if (map__at(d + 2, 2)) { map__next(m, "refused"); return; }
            m->pmp_port_got = (int)map__at(d + 10, 2); m->pmp_life = map__at(d + 12, 4);
        }
    }
    if (m->how == 2 && m->pmp_ip && m->pmp_port_got) { map__got(m, m->pmp_ip, m->pmp_port_got, m->pmp_life); m->pmp_port_got = 0; return; }
    if (now < m->next) return;
    if (m->tries >= 3) {
        if (m->open) { m->tries = 0; m->renew = now + 60000; }   // (renewing: again in a minute, it's still open)
        else map__next(m, "no answer");
        return;
    }
    map__ask(m, MAP_LIFE);
    m->next = now + (250u << m->tries++);
}
// one HTTP exchange with the router, a step a call: 0 not yet, -1 failed, else its status (its text: m->in)
static int map__http(netmap *m, const char *soap, const char *args) {
    Uint64 now = SDL_GetTicks();
    if (m->h == TCP_NONE) {
        udp_sock s = socket(2, 1, 0);
        if (s == UDP_BAD) return -1;
        udp__setup(s);
        udp__in a = udp__to((netaddr){ m->gw, m->up_port });
        (void)!connect(s, (void *)&a, sizeof a);   // (under way)
        m->h = (intptr_t)s; m->h0 = now; m->sent = m->nin = 0;
        char at[64], *body = NULL;
        udp_text((netaddr){ m->gw, m->up_port }, at, sizeof at);
        SDL_free(m->out);
        if (soap) SDL_asprintf(&body, "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
                                      "<u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>\r\n", soap, m->type[m->si], args, soap);
        m->nout = soap ? SDL_asprintf(&m->out, "POST %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"%s#%s\"\r\nContent-Length: %d\r\n\r\n%s",
                                       m->ctl[m->si], at, m->type[m->si], soap, (int)strlen(body), body)
                       : SDL_asprintf(&m->out, "GET %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", m->path, at);
        SDL_free(body);
        if (!m->in) m->in = malloc(65536);
    }
    bool done = false, dead = now - m->h0 > 4000;
    if (m->sent < m->nout) {
        int k = tcp_send(m->h, m->out + m->sent, m->nout - m->sent);
        if (k > 0) m->sent += k;
        else if (k < 0 && m->sent) dead = true;   // (before the first byte: still connecting)
    } else for (int k; !done && !dead; ) {
        k = tcp_recv(m->h, m->in + m->nin, 65535 - m->nin);
        if (k > 0) m->nin += k;
        else if (k < 0) done = true;
        m->in[m->nin] = 0;
        if (m->nin >= 65535) done = true;
        const char *head = strstr(m->in, "\r\n\r\n"), *len = head ? SDL_strcasestr(m->in, "content-length:") : NULL;
        if (len && len < head && m->in + m->nin - head - 4 >= SDL_atoi(len + 15)) done = true;
        if (k == 0) break;
    }
    if (!done && !dead) return 0;
    tcp_close(m->h); m->h = TCP_NONE;
    int status = 0;
    if (dead || !m->nin || SDL_sscanf(m->in, "HTTP/%*d.%*d %d", &status) != 1 || status < 100) return -1;
    return status;
}
static const char *xml_in(const char *p, const char *end, const char *tag, char *out, int cap) {   // <tag>text</tag>: -> after it, NULL: none (only what an address or a path is written with)
    char open_[64], close_[64];
    SDL_snprintf(open_, sizeof open_, "<%s>", tag); SDL_snprintf(close_, sizeof close_, "</%s>", tag);
    const char *a = strstr(p, open_), *b = a ? strstr(a, close_) : NULL;
    if (!b || b > end) return NULL;
    a += strlen(open_);
    while (a < b && SDL_isspace((unsigned char)*a)) a++;
    int n = 0;
    for (; a < b && n < cap - 1 && *a > ' ' && *a < 127 && !strchr("\"<>", *a); a++) out[n++] = *a;
    out[n] = 0;
    return b + strlen(close_);
}
static void map__upnp(netmap *m, Uint64 now) {
    if (m->phase == 0) {                  // (who's the router here? twice: these get lost)
        if (!m->t0) m->t0 = now;
        if (now >= m->next && m->tries < 2) {
            m->next = now + 1000; m->tries++;
            for (int v = 1; v <= 2; v++) {
                char q[256];
                SDL_snprintf(q, sizeof q, "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:%d\r\n\r\n", v);
                udp_send(m->s, m->ssdp, (const uint8_t *)q, (int)strlen(q));
            }
        }
        char d[2048];
        netaddr from;
        for (int n; (n = udp_recv(m->s, &from, (uint8_t *)d, sizeof d - 1)) >= 0; ) {
            d[n] = 0;
            const char *loc = from.ip == m->gw ? SDL_strcasestr(d, "location:") : NULL;
            unsigned a, b, c, e; int port = 80, used = 0;
            if (!loc || !(strstr(d, "InternetGatewayDevice") || strstr(d, "WAN"))) continue;
            for (loc += 9; *loc == ' '; loc++) {}
            if (SDL_sscanf(loc, "http://%u.%u.%u.%u%n", &a, &b, &c, &e, &used) < 4 || !used || (a << 24 | b << 16 | c << 8 | e) != m->gw) continue;   // (itself, nobody else)
            loc += used;
            if (*loc == ':') { port = SDL_atoi(++loc); while (SDL_isdigit((unsigned char)*loc)) loc++; }
            if (port < 1 || port > 65535) continue;
            int k = 0;
            for (; *loc > ' ' && *loc < 127 && k < (int)sizeof m->path - 1; loc++) m->path[k++] = *loc;
            m->path[k] = 0;
            if (m->path[0] != '/') SDL_strlcpy(m->path, "/", sizeof m->path);
            m->up_port = (uint16_t)port; m->phase = 1;
            return;
        }
        if (now - m->t0 > 2500) map__next(m, "no router answered");
        return;
    }
    if (m->phase == 1) {
        int st = map__http(m, NULL, NULL);
        if (!st) return;
        if (st != 200) { map__next(m, "no description"); return; }
        m->ns = m->si = 0;
        for (int want = 0; want < 2; want++) for (const char *p = m->in, *q; (p = strstr(p, "<service>")) && (q = strstr(p, "</service>")) && m->ns < 2; p = q) {
            char *type = m->type[m->ns], *ctl = m->ctl[m->ns];
            if (!xml_in(p, q, "serviceType", type, sizeof m->type[0]) || !strstr(type, want ? "WANPPPConnection" : "WANIPConnection") || !xml_in(p, q, "controlURL", ctl, sizeof m->ctl[0])) continue;
            if (!SDL_strncmp(ctl, "http://", 7)) {   // (whole: its path, at this router; another port of its: that one)
                char *port = strchr(ctl + 7, ':'), *sl = strchr(ctl + 7, '/');
                if (port && (!sl || port < sl)) m->up_port = (uint16_t)SDL_atoi(port + 1);
                memmove(ctl, sl ? sl : "/", strlen(sl ? sl : "/") + 1);
            } else if (ctl[0] != '/') { memmove(ctl + 1, ctl, strlen(ctl) < sizeof m->ctl[0] - 1 ? strlen(ctl) + 1 : 0); ctl[0] = '/'; ctl[sizeof m->ctl[0] - 1] = 0; }
            m->ns++;
        }
        if (!m->ns) { map__next(m, "it can't open ports"); return; }
        m->ext = m->port; m->lease = MAP_LIFE; m->conflicts = 0; m->phase = 2;
        return;
    }
    if (m->phase == 2) {
        char args[600];
        SDL_snprintf(args, sizeof args, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol><NewInternalPort>%d</NewInternalPort><NewInternalClient>%u.%u.%u.%u</NewInternalClient>"
                     "<NewEnabled>1</NewEnabled><NewPortMappingDescription>Replay</NewPortMappingDescription><NewLeaseDuration>%u</NewLeaseDuration>",
                     m->ext, m->port, m->me >> 24, m->me >> 16 & 255, m->me >> 8 & 255, m->me & 255, m->lease);
        int st = map__http(m, "AddPortMapping", args);
        if (!st) return;
        if (st == 200) { m->phase = 3; return; }
        char code[16] = "";
        if (st > 0) xml_in(m->in, m->in + m->nin, "errorCode", code, sizeof code);
        int no = SDL_atoi(code);
        if (no == 725 && m->lease) { m->lease = 0; return; }   // (only for good: taken off when we leave)
        if ((no == 718 || no == 724) && !m->open && m->conflicts < 4) { m->conflicts++; m->ext++; return; }   // (somebody else's: the next port)
        if (m->open) { m->phase = 4; m->renew = now + 60000; return; }
        if (++m->si < m->ns) return;
        map__next(m, "refused");
        return;
    }
    if (m->phase == 3) {
        int st = map__http(m, "GetExternalIPAddress", "");
        if (!st) return;
        char ip[40] = "";
        unsigned a, b, c, d;
        if (st != 200 || !xml_in(m->in, m->in + m->nin, "NewExternalIPAddress", ip, sizeof ip) || SDL_sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) { map__next(m, "no outside address"); return; }
        m->phase = 4;
        map__got(m, (a & 255) << 24 | (b & 255) << 16 | (c & 255) << 8 | (d & 255), m->ext, m->lease);
    }
}
static bool map_tick(netmap *m) {         // -> true: it's just known (opened, or nobody did)
    Uint64 now = SDL_GetTicks();
    if (!m->how) return false;
    if (m->open) {
        if (now < m->renew) return false;
        if (m->how == 3 && m->phase == 4) m->phase = 2;
    }
    bool was = m->open;
    if (!m->gw || m->s == UDP_BAD) { SDL_strlcpy(m->why, "no router here", sizeof m->why); m->how = 0; return true; }
    if (m->how == 3) map__upnp(m, now); else map__pmp(m, now);
    return !m->how || (m->open && !was);
}
static void map_free(netmap *m) {         // closed again, if it was opened (half a second at most)
    if (!m) return;
    if (m->h != TCP_NONE) { tcp_close(m->h); m->h = TCP_NONE; }
    if (m->open && m->how && m->how < 3) for (int i = 0; i < 2; i++) map__ask(m, 0);
    else if (m->open && m->how == 3) {
        char args[256];
        SDL_snprintf(args, sizeof args, "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>UDP</NewProtocol>", m->got.port);
        for (Uint64 t0 = SDL_GetTicks(); SDL_GetTicks() - t0 < 500 && !map__http(m, "DeletePortMapping", args); ) SDL_Delay(2);
        if (m->h != TCP_NONE) tcp_close(m->h);
    }
    if (m->s != UDP_BAD) UDP_CLOSE(m->s);
    SDL_free(m->out); free(m->in);
    free(m);
}

// ---- a state: rows (a node's component; kind "": the node itself), in their keys' order, shared by states ------------------

#define NSEP '\x01'                       // (below any name's character: "/a\x01kind" before "/a/b\x01...")
typedef struct netrow { int refs; uint32_t ver; node_h h; int plen; char *key; value v; } netrow;   // (key: path, NSEP, kind)
typedef struct nset { netrow **r; int n, cap; } nset;
static const char *row_kind(const netrow *r) { return r->key + r->plen + 1; }
static netrow *row_new(const char *key, value v) {
    const char *sep = strchr(key, NSEP);
    netrow *r = calloc(1, sizeof *r);
    r->refs = 1; r->key = SDL_strdup(key); r->plen = sep ? (int)(sep - key) : (int)strlen(key); r->v = v;
    return r;
}
static void row_drop(netrow *r) { if (r && --r->refs == 0) { SDL_free(r->key); value_free(&r->v); free(r); } }
static void set_push(nset *s, netrow *r) {   // (takes the reference)
    if (s->n == s->cap) { s->cap = s->cap ? s->cap * 2 : 16; s->r = realloc(s->r, sizeof *s->r * (size_t)s->cap); }
    s->r[s->n++] = r;
}
static void set_free(nset *s) { for (int i = 0; i < s->n; i++) row_drop(s->r[i]); free(s->r); *s = (nset){ 0 }; }
static nset set_copy(const nset *s) { nset o = { 0 }; for (int i = 0; i < s->n; i++) { s->r[i]->refs++; set_push(&o, s->r[i]); } return o; }
static int SDLCALL row_order(const void *a, const void *b) { return strcmp((*(netrow *const *)a)->key, (*(netrow *const *)b)->key); }
static netrow *set_find(const nset *s, const char *key) {
    int lo = 0, hi = s->n;
    while (lo < hi) { int m = (lo + hi) / 2, c = strcmp(s->r[m]->key, key); if (!c) return s->r[m]; if (c < 0) lo = m + 1; else hi = m; }
    return NULL;
}
static bool under(const char *path, int plen, const char *root) {   // that node or below it
    size_t n = strlen(root);
    return (size_t)plen >= n && !strncmp(path, root, n) && ((size_t)plen == n || path[n] == '/');
}

// ---- tags ----

static const value *tag_get(const value *t, const char *k) { return t && t->kind == V_OBJ ? value_get(t, k) : NULL; }
static bool tag_on(const value *t, const char *k) { const value *v = tag_get(t, k); return v && (v->kind == V_BOOL ? v->b : v->kind != V_NULL); }
static double rep_num(const value *t, const char *k, double none) { const value *v = tag_get(t, k); return v && v->kind == V_NUM ? v->n : none; }
static int tag_by(const value *t) {       // whose, as it says
    const value *b = t && t->kind == V_OBJ ? value_get(t, "by") : t;
    return b && b->kind == V_NUM && b->n >= 1 && b->n <= NET_PLAYERS ? (int)b->n : 1;
}

// ---- a session -------------------------------------------------------------------------------------------------------

enum { NET_PROTOCOL = 3 };                // (moves when the messages do)
enum { HIST = 64, CMDS = 256, GUESSES = 64, VIEWS = 180, PAST = 120, EVENTS = 256 };
typedef struct netstate { int seq, ack; double at; nset s; value held; } netstate;   // ack: our commands the sender had used; held: the scopes that aren't of now ([root, when they were, ...]: a decision pending, or their own rate)
typedef struct nguess { double t; nset s; } nguess;
typedef struct nscope {                   // one we're shown (its root's path)
    char root[256];
    double fixed;                         // when the last state it was put right by was made (theirs; -1: none yet)
    double fixed_t, shows, showed;        // (which of the sender's times it shows; the tick before)
    nguess g[GUESSES]; int ng;            // our guesses, by time
    bool seen, moves;
} nscope;
typedef struct ncmd { int seq; double dt; bool same; nset s; } ncmd;
typedef struct nview { double at; int tick; value seen; } nview;
typedef struct nused { int seq; nset s; } nused;
typedef struct npast { char path[256]; nused u[PAST]; int n; } npast;   // a node of ours their commands drive, by the command it ran on
typedef struct ngain { char *path; double g; } ngain;
typedef struct npeer {
    bool on;
    netaddr a;
    uint32_t nonce;
    uint8_t pk[32]; bool known;           // (their machine's key: it signed what we asked)
    Uint64 heard_ms;
    // theirs
    netstate h[HIST]; int nh;               // the states they sent, oldest first
    nscope *sc; int nsc;
    double off, rtt, rtt_min; bool has_off, has_rtt;
    double heard_at, heard_got; bool heard;   // (their last clock, echoed)
    nview v[VIEWS]; int nv;
    ncmd q[CMDS]; int loaded, used, qmax, stall; nset last_cmd; bool has_cmd;   // (the host: their commands waiting)
    npast *past; int npast;
    int ev_got;
    // what they have of ours
    int acked, cmd_ack, ev_ack;
    netstate out[HIST]; int nout;           // our states to them, until acknowledged
    ngain *gain; int ngain;               // (with a budget: what waits its turn)
    struct { int id, count, got; uint8_t have[256]; int len[256]; uint8_t *p; Uint64 at; } part[4];   // (messages in pieces, coming)
    uint16_t msg;                         // (ours to them: numbered)
} npeer;
typedef struct nev { int seq; char *name, *data; } nev;
struct net {
    world *w;
    code *c;
    int me, state;
    bool in[NET_SEATS + 1];
    npeer *p;                             // [1..4] (the others only talk to 1)
    double now, next_send, next_keys, rate, keys;
    int tick;
    netstate last; int seq;               // the last state, whole (each player's own: npeer.out)
    struct { char path[256]; int players; } *no; int nno;   // (the host: what's kept from whom, a bit a player)
    int budget;                           // bytes of states to a player a send, 0: no limit
    nset held;                            // (what a held scope was when last sent)
    ncmd cmds[CMDS];                      // our commands, by tick
    nev ev[EVENTS]; int nev, evseq;
    mpbuf m[NET_SEATS + 1];             // (this update's messages, one datagram a player)
    nset cache; uint32_t cache_shape;     // (the last state captured: rows not written since are shared)
    // the pretend network's
    netsim *sim;
    // UDP's
    netsock s;
    bool has_s;
    netmap *map;                          // (the host: the router, asked to open our port)
    char game[64], why[200];
    uint32_t token, nonce, sum;           // (sum: the game's files, added up: everyone's the same)
    uint64_t summed;                      // (when it was last counted again)
    netaddr to[64]; int nto;              // (joining: who's asked)
    uint8_t pk[32], sk[64], secret[32];   // (this machine's key; the host's own secret: what it asks a comer to sign)
    bool watch;                           // (joining: to look on)
    // through an introducer
    char room[64];
    netaddr intro;
    bool met, relayed;                    // (joining: it said where the host is; a relay asked for)
    Uint64 intro_ms;
    struct { netaddr a[24]; int n; Uint64 till; uint32_t nonce; } punch[8]; int probes; char cookie[33];   // (the host: joiners told of, sent something so our router lets them in)
    Uint64 asked_ms, began_ms;
};

static uint32_t game_sum(world *w);
static void net_say(net *n, const char *text) { SDL_strlcpy(n->why, text, sizeof n->why); SDL_Log("net: %s", text); }
static int owner(net *n, const value *t) { int by = tag_by(t); return n->in[by] ? by : 1; }
static const value *tag_of(net *n, node_h h) {
    int k = world_kind(n->w, "replicate", false);
    return k >= 0 && world_has(n->w, h, k) ? world_get_value(n->w, h, k) : NULL;
}

// a scope as it is now: its root and below, but what has a tag of its own
static void capture(net *n, node_h h, bool top, nset *out) {
    char key[1400];
    int plen = world_path(n->w, h, key, 1200);
    if (plen <= 0 || plen >= 1200) return;
    if (!top && tag_of(n, h)) return;
    key[plen] = NSEP; key[plen + 1] = 0;
    set_push(out, row_new(key, value_null()));
    bool shared = n->cache_shape == world_shape(n->w);
    for (int i = 0; i < world_ncomps(n->w, h); i++) {
        int k = world_comp(n->w, h, i);
        SDL_strlcpy(key + plen + 1, world_kind_name(n->w, k), sizeof key - (size_t)plen - 1);
        uint32_t ver = world_version(n->w, h, k);
        netrow *was = shared ? set_find(&n->cache, key) : NULL;
        if (was && was->ver == ver && was->h.idx == h.idx && was->h.gen == h.gen) { was->refs++; set_push(out, was); continue; }
        netrow *r = row_new(key, world_to_value(n->w, h, k));
        r->ver = ver; r->h = h;
        set_push(out, r);
    }
    for (node_h c = world_first(n->w, h); c.idx; c = world_next(n->w, c)) capture(n, c, false, out);
}
static nset captured(net *n, node_h h) {
    nset s = { 0 };
    capture(n, h, true, &s);
    if (s.n) qsort(s.r, (size_t)s.n, sizeof *s.r, row_order);
    return s;
}

// a scope made what those rows say: what differs written, what they don't have taken off (tag false: the tag left alone)
static void put(net *n, const char *root, const nset *want, bool tag) {
    node_h h = world_at(n->w, root);
    nset cur = { 0 };
    if (h.idx) cur = captured(n, h);
    int i = 0, j = 0;
    while (i < want->n || j < cur.n) {
        if (i < want->n && !under(want->r[i]->key, want->r[i]->plen, root)) { i++; continue; }
        int c = i >= want->n ? 1 : j >= cur.n ? -1 : strcmp(want->r[i]->key, cur.r[j]->key);
        const netrow *a = c <= 0 ? want->r[i] : NULL, *b = c >= 0 ? cur.r[j] : NULL;
        if (a) i++;
        if (b) j++;
        const netrow *r = a ? a : b;
        const char *kind = row_kind(r);
        if (a && b && (a == b || value_equal(&a->v, &b->v))) continue;
        if (!tag && !strcmp(kind, "replicate")) continue;
        char path[1200];
        SDL_snprintf(path, sizeof path, "%.*s", r->plen, r->key);
        node_h at = world_at(n->w, path);
        if (!a) {
            if (!at.idx) continue;        // (gone with its parent)
            if (!*kind) { if (strcmp(path, root)) world_remove(n->w, at); }
            else { int k = world_kind(n->w, kind, false); if (k >= 0 && world_has(n->w, at, k)) world_detach(n->w, at, k); }
            continue;
        }
        if (!at.idx) at = world_spawn(n->w, path);
        if (!*kind || !at.idx) continue;
        int k = world_kind(n->w, kind, true);
        char err[256];
        if (k < 0) continue;
        if (!world_has(n->w, at, k)) world_attach(n->w, at, k);
        world_assign_value(n->w, at, k, &a->v, err, sizeof err);
    }
    set_free(&cur);
}

// ---- messages out ----

static void say(net *n, int to, value *m) { mp_write(&n->m[to], m); value_free(m); }
static value message(const char *name) { value m = value_list(); value_push(&m, value_str(name)); return m; }
static void add_num(value *m, double d) { value_push(m, value_num(d)); }

enum { PIECE = 1100 };
static void raw_send(net *n, int to, const uint8_t *p, int len) {
    if (n->sim) { sim__send(n->sim, n->me, to, p, len); return; }
    npeer *q = &n->p[to];
    int count = (len + PIECE - 1) / PIECE;
    if (count > 255) { SDL_Log("net: a message of %d KB: too big, not sent", len / 1024); return; }
    uint8_t d[PIECE + 16];
    q->msg++;
    for (int i = 0; i < count; i++) {
        int k = SDL_min(PIECE, len - i * PIECE);
        memcpy(d, "RPD2", 4);
        d[4] = (uint8_t)(n->token >> 24); d[5] = (uint8_t)(n->token >> 16); d[6] = (uint8_t)(n->token >> 8); d[7] = (uint8_t)n->token;
        d[8] = (uint8_t)n->me; d[9] = (uint8_t)(q->msg >> 8); d[10] = (uint8_t)q->msg; d[11] = (uint8_t)i; d[12] = (uint8_t)count;
        memcpy(d + 13, p + i * PIECE, (size_t)k);
        sock_send(&n->s, q->a, d, k + 13);
    }
}
static void flush(net *n) {
    for (int i = 1; i <= NET_SEATS; i++) {
        if (n->m[i].n && n->p[i].on) raw_send(n, i, n->m[i].p, n->m[i].n);
        n->m[i].n = 0;
    }
}

static void roots_of(net *n, node_h h, node_h *out, int *k, int max) {
    if (tag_of(n, h) && *k < max) out[(*k)++] = h;
    for (node_h c = world_first(n->w, h); c.idx; c = world_next(n->w, c)) roots_of(n, c, out, k, max);
}
enum { ROOTS = 1024 };
static node_h ROOTS_OF[ROOTS];            // (used at once, one session at a time)

static void state_free(netstate *s) { set_free(&s->s); value_free(&s->held); }
static const char *tag_root(const nset *s, const netrow *r) {   // the nearest node up with a tag, in that state (its path; good till the next call)
    static char at[1400];
    SDL_snprintf(at, sizeof at, "%.*s", r->plen, r->key);
    for (;;) {
        size_t len = strlen(at);
        SDL_snprintf(at + len, sizeof at - len, "%creplicate", NSEP);
        bool has = set_find(s, at) != NULL;
        at[len] = 0;
        if (has) return at;
        char *sl = strrchr(at, '/');
        if (!sl || sl == at) return "";
        *sl = 0;
    }
}
static double held_at(const netstate *s, const char *root) {   // when that scope was as it says, -1: now
    for (int i = 0; i + 1 < s->held.count; i += 2) if (s->held.items[i].kind == V_STR && !strcmp(s->held.items[i].s, root)) return at_num(&s->held, i + 1);
    return -1;
}
static bool same_nodes(const nset *a, const nset *b, const char *root) {   // the scope's nodes, whatever they hold
    int i = 0, j = 0;
    for (;;) {
        while (i < a->n && (*row_kind(a->r[i]) || !under(a->r[i]->key, a->r[i]->plen, root))) i++;
        while (j < b->n && (*row_kind(b->r[j]) || !under(b->r[j]->key, b->r[j]->plen, root))) j++;
        if (i >= a->n || j >= b->n) return i >= a->n && j >= b->n;
        if (strcmp(a->r[i++]->key, b->r[j++]->key)) return false;
    }
}
typedef struct npart { char *path; nset s; double was, priority; int no, by; } npart;   // (a scope as it goes: its rows, when they're from (-1: now), who it's kept from: a bit a player)
static bool rows_equal(const nset *a, const nset *b) {
    if (a->n != b->n) return false;
    for (int i = 0; i < a->n; i++) if (a->r[i] != b->r[i] && (strcmp(a->r[i]->key, b->r[i]->key) || !value_equal(&a->r[i]->v, &b->r[i]->v))) return false;
    return true;
}
static nset scope_in(const netstate *st, const char *root) {   // that scope as a state has it (none of the scopes below)
    nset o = { 0 };
    for (int i = 0; i < st->s.n; i++) if (under(st->s.r[i]->key, st->s.r[i]->plen, root) && !strcmp(tag_root(&st->s, st->s.r[i]), root)) { st->s.r[i]->refs++; set_push(&o, st->s.r[i]); }
    return o;
}
static int cost_of(const nset *s, const nset *base) {   // the bytes it takes, for who has base
    static mpbuf b;                       // (kept: one thread)
    b.n = 0;
    for (int i = 0; i < s->n; i++) {
        const netrow *was = base ? set_find(base, s->r[i]->key) : NULL;
        if (was && (was == s->r[i] || value_equal(&was->v, &s->r[i]->v))) continue;
        mp__str(&b, s->r[i]->key);
        mp_write(&b, &s->r[i]->v);
    }
    return b.n;
}
static bool interested(const net *n, const char *path, int player) {
    for (int i = 0; i < n->nno; i++) if (!strcmp(n->no[i].path, path)) return !(n->no[i].players >> player & 1);
    return true;
}
void net_interest(net *n, int player, const char *path, bool yes) {
    if (n->me != 1 || player < 2 || player > NET_SEATS || !path || strlen(path) >= sizeof n->no[0].path) return;
    int i = 0;
    while (i < n->nno && strcmp(n->no[i].path, path)) i++;
    if (i == n->nno) {
        if (yes) return;
        n->no = realloc(n->no, sizeof *n->no * (size_t)(n->nno + 1));
        memset(&n->no[n->nno++], 0, sizeof *n->no);
        SDL_strlcpy(n->no[i].path, path, sizeof n->no[i].path);
    }
    if (yes) n->no[i].players &= ~(1 << player); else n->no[i].players |= 1 << player;
    if (!n->no[i].players) n->no[i] = n->no[--n->nno];
}
static double *wait_of(npeer *q, const char *path) {   // how long that scope has waited its turn, by its priority
    for (int i = 0; i < q->ngain; i++) if (!strcmp(q->gain[i].path, path)) return &q->gain[i].g;
    q->gain = realloc(q->gain, sizeof *q->gain * (size_t)(q->ngain + 1));
    q->gain[q->ngain] = (ngain){ SDL_strdup(path), 0 };
    return &q->gain[q->ngain++].g;
}
// a player's own state: without what it's kept from, and with a budget, only as much of what changed as fits: who has waited
// most (each its priority) first, at least one; the others as it last had them, as from then
static netstate state_for(net *n, int player, const npart *part, int np, const nset *base) {
    npeer *q = &n->p[player];
    const netstate *last = q->nout ? &q->out[q->nout - 1] : NULL;
    netstate o = { .seq = n->seq, .at = n->now, .held = value_list() };
    typedef struct { nset was; double when; int keep, now; double gain; bool in, waits; } pick;
    pick *k = calloc((size_t)np + 1, sizeof *k);
    int sum = 0;
    for (int i = 0; i < np; i++) {
        k[i].when = part[i].was;
        k[i].in = part[i].by == player || !(part[i].no >> player & 1);
        if (!k[i].in || n->budget <= 0) continue;
        k[i].now = cost_of(&part[i].s, base);
        if (last) k[i].was = scope_in(last, part[i].path);
        if (rows_equal(&k[i].was, &part[i].s)) { sum += k[i].now; continue; }
        k[i].waits = true;
        double *g = wait_of(q, part[i].path);
        *g += part[i].priority;
        k[i].gain = *g;
        k[i].keep = cost_of(&k[i].was, base);
        sum += k[i].keep;
    }
    for (bool first = true;; first = false) {
        int best = -1;
        for (int i = 0; i < np; i++) if (k[i].waits && k[i].gain >= 0 && (best < 0 || k[i].gain > k[best].gain)) best = i;
        if (best < 0) break;
        if (first || sum - k[best].keep + k[best].now <= n->budget) {
            sum += k[best].now - k[best].keep;
            k[best].waits = false;
            *wait_of(q, part[best].path) = 0;
        } else k[best].gain = -1;         // (too much for what's left: a smaller one may fit)
    }
    for (int i = 0; i < np; i++) {
        if (!k[i].in) continue;
        const nset *from = &part[i].s;
        if (k[i].waits) {
            if (!k[i].was.n) continue;    // (it never had it: when its turn comes)
            from = &k[i].was;
            k[i].when = held_at(last, part[i].path);
            if (k[i].when < 0) k[i].when = last->at;
        }
        for (int j = 0; j < from->n; j++) { from->r[j]->refs++; set_push(&o.s, from->r[j]); }
        if (k[i].when >= 0) { value_push(&o.held, value_str(part[i].path)); value_push(&o.held, value_num(k[i].when)); }
    }
    for (int i = 0; i < np; i++) set_free(&k[i].was);
    free(k);
    for (int i = 0; i < q->ngain; i++) {  // (scopes that went: forgotten)
        if (world_at(n->w, q->gain[i].path).idx) continue;
        SDL_free(q->gain[i].path);
        q->gain[i--] = q->gain[--q->ngain];
    }
    if (o.s.n) qsort(o.s.r, (size_t)o.s.n, sizeof *o.s.r, row_order);
    return o;
}
static void send_states(net *n) {         // what's ours (the host: everything), against the last each other has
    int nr = 0, np = 0;
    roots_of(n, world_root(n->w), ROOTS_OF, &nr, ROOTS);
    npart *part = calloc((size_t)nr + 1, sizeof *part);
    nset all = { 0 };
    value held = value_list();
    bool some = n->budget > 0;            // (not everybody gets the same)
    for (int i = 0; i < nr; i++) {
        const value *t = tag_of(n, ROOTS_OF[i]);
        if (n->me != 1 && (owner(n, t) != n->me || tag_on(t, "cmd"))) continue;
        // held, or not its turn yet (its own rate; a node come or gone: at once): as in the last state, and since when
        const netstate *last = n->last.seq ? &n->last : NULL;
        double rate = rep_num(t, "rate", 0);
        bool hold = tag_on(t, "hold");
        char root[1200];
        world_path(n->w, ROOTS_OF[i], root, sizeof root);
        double was = last ? held_at(last, root) : -1;
        if (last && was < 0) was = last->at;
        char key[1202];
        SDL_snprintf(key, sizeof key, "%s%c", root, NSEP);
        bool keep = last && set_find(&last->s, key) && (hold || (rate > 0 && rate < n->rate && n->now - was < 1 / rate - 1e-9));
        nset now = { 0 };
        if (!keep || !hold) {
            capture(n, ROOTS_OF[i], true, &now);
            if (now.n) qsort(now.r, (size_t)now.n, sizeof *now.r, row_order);
            if (keep && !same_nodes(&now, &last->s, root)) keep = false;
        }
        if (keep) {
            value_push(&held, value_str(root)); value_push(&held, value_num(was));
            set_free(&now);
            now = scope_in(last, root);
        }
        npart *a = &part[np++];
        *a = (npart){ .path = SDL_strdup(root), .s = now, .was = keep ? was : -1, .priority = SDL_max(rep_num(t, "priority", 1), 0.01), .by = owner(n, t) };
        for (int p = 2; p <= NET_SEATS && n->nno; p++) if (!interested(n, root, p)) { a->no |= 1 << p; some = true; }
        for (int k = 0; k < now.n; k++) { now.r[k]->refs++; set_push(&all, now.r[k]); }
    }
    if (n->me == 1 || np) {
        if (all.n) qsort(all.r, (size_t)all.n, sizeof *all.r, row_order);
        set_free(&n->cache);
        n->cache = set_copy(&all);
        n->cache_shape = world_shape(n->w);
        state_free(&n->last);
        n->last = (netstate){ .seq = ++n->seq, .at = n->now, .s = all, .held = held };
        for (int p = 1; p <= NET_SEATS; p++) {
            npeer *q = &n->p[p];
            if (!q->on) continue;
            const nset *base = NULL;
            for (int i = 0; i < q->nout; i++) if (q->out[i].seq == q->acked) base = &q->out[i].s;
            netstate o = some ? state_for(n, p, part, np, base) : (netstate){ .seq = n->seq, .at = n->now, .s = set_copy(&all), .held = value_copy(&held) };
            value m = message("s"), sets = value_list(), dels = value_list();
            int who = 0;
            for (int i = 1; i <= NET_PLAYERS; i++) who |= n->in[i] << i;
            add_num(&m, n->seq); add_num(&m, base ? q->acked : 0); add_num(&m, n->now); add_num(&m, q->used); add_num(&m, who);
            int i = 0, j = 0;
            while (i < o.s.n || (base && j < base->n)) {
                int c = i >= o.s.n ? 1 : !base || j >= base->n ? -1 : strcmp(o.s.r[i]->key, base->r[j]->key);
                const netrow *a = c <= 0 ? o.s.r[i++] : NULL, *b = c >= 0 ? base->r[j++] : NULL;
                if (a && b && (a == b || value_equal(&a->v, &b->v))) continue;
                if (a) { value_push(&sets, value_str(a->key)); value_push(&sets, value_copy(&a->v)); }
                else value_push(&dels, value_str(b->key));
            }
            value_push(&m, sets); value_push(&m, dels); value_push(&m, value_copy(&o.held));
            say(n, p, &m);
            if (q->nout == HIST) { state_free(&q->out[0]); memmove(q->out, q->out + 1, sizeof *q->out * (HIST - 1)); q->nout--; }
            q->out[q->nout++] = o;        // (kept until acknowledged)
        }
    } else { set_free(&all); value_free(&held); }
    for (int i = 0; i < np; i++) { SDL_free(part[i].path); set_free(&part[i].s); }
    free(part);
}

static int root_number(const char *s) { uint32_t h = 2166136261u; for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u; return (int)((h ^ h >> 16) & 0xffff); }
static void send_clocks(net *n) {
    for (int p = 1; p <= NET_SEATS; p++) {
        npeer *q = &n->p[p];
        if (!q->on) continue;
        value m = message("c"), seen = value_list();   // (which of their times we show: the scope's number, 0.1 ms: ones that move on their own)
        add_num(&m, SDL_round(n->now * 10000)); add_num(&m, n->tick);   // (times: 0.1 ms, whole numbers are short)
        add_num(&m, q->heard ? SDL_round(q->heard_at * 10000) : -1); add_num(&m, q->heard ? SDL_round((n->now - q->heard_got) * 10000) : 0);
        add_num(&m, q->nh ? q->h[q->nh - 1].seq : 0);   // (theirs we have)
        add_num(&m, q->qmax); add_num(&m, q->ev_got);
        for (int i = 0; i < q->nsc; i++) if (q->sc[i].shows > 0 && q->sc[i].moves) { add_num(&seen, root_number(q->sc[i].root)); add_num(&seen, SDL_round(q->sc[i].showed * 10000)); }
        value_push(&m, seen);
        say(n, p, &m);
    }
}

// our input nodes, this tick's command; to the host with each it hasn't got
static bool rows_same(const nset *a, const nset *b) {
    if (a->n != b->n) return false;
    for (int i = 0; i < a->n; i++) if (a->r[i] != b->r[i] && (strcmp(a->r[i]->key, b->r[i]->key) || !value_equal(&a->r[i]->v, &b->r[i]->v))) return false;
    return true;
}
static void record_cmd(net *n, double dt) {
    n->tick++;
    int nr = 0;
    roots_of(n, world_root(n->w), ROOTS_OF, &nr, ROOTS);
    nset s = { 0 };
    for (int i = 0; i < nr; i++) { const value *t = tag_of(n, ROOTS_OF[i]); if (tag_on(t, "cmd") && owner(n, t) == n->me) capture(n, ROOTS_OF[i], true, &s); }
    if (s.n) qsort(s.r, (size_t)s.n, sizeof *s.r, row_order);
    ncmd *c = &n->cmds[n->tick % CMDS], *before = &n->cmds[(n->tick - 1 + CMDS) % CMDS];
    set_free(&c->s);
    *c = (ncmd){ n->tick, dt, before->seq == n->tick - 1 && rows_same(&before->s, &s), s };
}
static void send_cmds(net *n) {
    npeer *q = &n->p[1];
    if (n->me == 1 || !q->on || !n->cmds[n->tick % CMDS].s.n) return;
    int first = SDL_max(q->cmd_ack + 1, SDL_max(1, n->tick - 31));
    value m = message("k"), list = value_list();
    add_num(&m, first);
    for (int i = first; i <= n->tick; i++) {
        ncmd *c = &n->cmds[i % CMDS];
        if (c->same && c->seq == i) { value_push(&list, value_null()); continue; }   // (as the one before it, which the host has or comes first)
        value rows = value_list();
        for (int k = 0; k < c->s.n; k++) if (strcmp(row_kind(c->s.r[k]), "replicate")) { value_push(&rows, value_str(c->s.r[k]->key)); value_push(&rows, value_copy(&c->s.r[k]->v)); }
        value_push(&list, rows);
    }
    value_push(&m, list);
    say(n, 1, &m);
}
void net_event(net *n, const char *name, const char *data) {
    if (n->me != 1) return;
    if (n->nev == EVENTS) { SDL_free(n->ev[0].name); SDL_free(n->ev[0].data); memmove(n->ev, n->ev + 1, sizeof *n->ev * (EVENTS - 1)); n->nev--; }
    n->ev[n->nev++] = (nev){ ++n->evseq, SDL_strdup(name), SDL_strdup(data ? data : "") };
}
static void send_events(net *n) {
    int low = n->evseq;
    for (int p = 1; p <= NET_SEATS; p++) {
        npeer *q = &n->p[p];
        if (!q->on) continue;
        low = SDL_min(low, q->ev_ack);
        value m = message("e"), list = value_list();
        int k = 0, first = 0;
        for (int i = 0; i < n->nev && k < 64; i++) if (n->ev[i].seq > q->ev_ack) {
            if (!k++) first = n->ev[i].seq;
            value_push(&list, value_str(n->ev[i].name)); value_push(&list, value_str(n->ev[i].data));
        }
        add_num(&m, first);               // (numbered from here: what came before isn't for it, or is gone)
        value_push(&m, list);
        if (k) say(n, p, &m); else value_free(&m);
    }
    int gone = 0;
    while (gone < n->nev && n->ev[gone].seq <= low) { SDL_free(n->ev[gone].name); SDL_free(n->ev[gone].data); gone++; }
    if (gone) memmove(n->ev, n->ev + gone, sizeof *n->ev * (size_t)(n->nev -= gone));
}

// ---- messages in ----

static void on_state(net *n, int from, const value *m) {
    npeer *q = &n->p[from];
    int seq = (int)at_num(m, 1), base = (int)at_num(m, 2), who = (int)at_num(m, 5);
    const value *sets = at_any(m, 6, V_LIST), *dels = at_any(m, 7, V_LIST);
    if (seq <= 0 || !sets || !dels || (q->nh && seq <= q->h[q->nh - 1].seq)) return;   // (old, or twice)
    const nset *b = NULL;
    for (int i = 0; i < q->nh; i++) if (q->h[i].seq == base) b = &q->h[i].s;
    if (base && !b) return;               // (from one we haven't: the next will be from the last we said)
    nset s = { 0 }, add = { 0 };
    for (int i = 0; i + 1 < sets->count; i += 2) {
        const char *key = sets->items[i].kind == V_STR ? sets->items[i].s : "";
        if (key[0] == '/' && strchr(key, NSEP) && strlen(key) < 1300) set_push(&add, row_new(key, value_copy(&sets->items[i + 1])));
    }
    if (add.n) qsort(add.r, (size_t)add.n, sizeof *add.r, row_order);
    int i = 0, j = 0;
    while (i < add.n || (b && j < b->n)) {
        int c = i >= add.n ? 1 : !b || j >= b->n ? -1 : strcmp(add.r[i]->key, b->r[j]->key);
        netrow *r = c <= 0 ? add.r[i++] : b->r[j];
        if (c >= 0) j++;
        if (c > 0) {
            bool gone = false;
            for (int k = 0; k < dels->count && !gone; k++) gone = dels->items[k].kind == V_STR && !strcmp(dels->items[k].s, r->key);
            if (gone) continue;
        }
        r->refs++;
        set_push(&s, r);
    }
    set_free(&add);
    if (from == 1) for (int p = 1; p <= NET_PLAYERS; p++) n->in[p] = who >> p & 1;
    if (q->nh == HIST) { state_free(&q->h[0]); memmove(q->h, q->h + 1, sizeof *q->h * (HIST - 1)); q->nh--; }
    q->h[q->nh++] = (netstate){ seq, (int)at_num(m, 4), at_num(m, 3), s, at_any(m, 8, V_LIST) ? value_copy(at_any(m, 8, V_LIST)) : value_null() };
}
static void on_clock(net *n, int from, const value *m) {
    npeer *q = &n->p[from];
    double at = at_num(m, 1) / 10000, echo = at_num(m, 3) / 10000, held = at_num(m, 4) / 10000;
    const value *seen = at_any(m, 8, V_LIST);
    if (!seen) return;
    double d = n->now - at;               // (the least: the fastest trip; let up slowly, for a trip that got longer)
    q->off = !q->has_off || d < q->off ? d : q->off + (d - q->off) * 0.01;
    q->has_off = true;
    if (echo >= 0 && q->heard) {
        double r = SDL_max(0.0, n->now - echo - held);
        q->rtt = q->has_rtt ? q->rtt * 0.9 + r * 0.1 : r;
        q->rtt_min = !q->has_rtt || r < q->rtt_min ? r : q->rtt_min + (r - q->rtt_min) * 0.01;
        q->has_rtt = true;
    }
    if (q->nv && at <= q->v[q->nv - 1].at) return;   // (old)
    q->heard = true; q->heard_at = at; q->heard_got = n->now;
    int ack = (int)at_num(m, 5);
    q->acked = ack ? SDL_max(q->acked, ack) : 0;
    if (q->acked > n->seq) q->acked = 0;
    q->cmd_ack = SDL_max(q->cmd_ack, (int)at_num(m, 6));
    q->ev_ack = SDL_max(q->ev_ack, (int)at_num(m, 7));
    if (q->nv == VIEWS) { value_free(&q->v[0].seen); memmove(q->v, q->v + 1, sizeof *q->v * (VIEWS - 1)); q->nv--; }
    q->v[q->nv++] = (nview){ at, (int)at_num(m, 2), value_copy(seen) };
}
static void on_cmds(net *n, int from, const value *m) {   // (the host)
    npeer *q = &n->p[from];
    int first = (int)at_num(m, 1);
    const value *list = at_any(m, 2, V_LIST);
    if (n->me != 1 || !list || first <= 0 || list->count > 64) return;
    for (int i = 0; i < list->count; i++) {
        int seq = first + i;
        ncmd *c = &q->q[seq % CMDS];
        if (seq <= q->loaded || c->seq == seq) continue;
        if (q->qmax && seq > q->qmax + CMDS / 2) return;
        nset s = { 0 };
        const value *rows = &list->items[i];
        if (rows->kind == V_LIST) {
            for (int k = 0; k + 1 < rows->count; k += 2)
                if (rows->items[k].kind == V_STR && rows->items[k].s[0] == '/' && strchr(rows->items[k].s, NSEP) && strlen(rows->items[k].s) < 1300) set_push(&s, row_new(rows->items[k].s, value_copy(&rows->items[k + 1])));
            if (s.n) qsort(s.r, (size_t)s.n, sizeof *s.r, row_order);
        } else {
            const ncmd *b = &q->q[(seq - 1) % CMDS];
            if (b->seq == seq - 1) s = set_copy(&b->s);
            else if (q->has_cmd && q->loaded == seq - 1) s = set_copy(&q->last_cmd);
            else continue;                // (as one we never had)
        }
        set_free(&c->s);
        *c = (ncmd){ .seq = seq, .s = s };
        q->qmax = SDL_max(q->qmax, seq);
    }
}
static void on_events(net *n, int from, const value *m) {
    npeer *q = &n->p[from];
    int first = (int)at_num(m, 1);
    const value *list = at_any(m, 2, V_LIST);
    if (from != 1 || !list || first <= 0) return;
    if (first > q->ev_got + 1) q->ev_got = first - 1;
    for (int i = 0; i + 1 < list->count; i += 2) {
        int seq = first + i / 2;
        if (seq != q->ev_got + 1 || list->items[i].kind != V_STR || list->items[i + 1].kind != V_STR) continue;
        q->ev_got = seq;
        code_event(n->c, list->items[i].s, list->items[i + 1].s);
    }
}
static void on_bytes(net *n, int from, const uint8_t *p, int len) {
    if (from < 1 || from > NET_SEATS || !n->p[from].on) return;
    n->p[from].heard_ms = SDL_GetTicks();
    for (int at = 0; at < len; ) {
        value m;
        int k = mp_read(p + at, len - at, &m);
        if (!k) return;                   // (a bad packet: the rest dropped)
        at += k;
        const char *t = at_str(&m, 0);
        if (from > NET_PLAYERS && strcmp(t, "c")) {}   // (who watches has no say)
        else if (!strcmp(t, "s")) on_state(n, from, &m);
        else if (!strcmp(t, "c")) on_clock(n, from, &m);
        else if (!strcmp(t, "k")) on_cmds(n, from, &m);
        else if (!strcmp(t, "e")) on_events(n, from, &m);
        value_free(&m);
    }
}

// ---- seats ----

static void peer_reset(npeer *q) {
    for (int i = 0; i < q->nh; i++) state_free(&q->h[i]);
    for (int i = 0; i < q->nsc; i++) for (int k = 0; k < q->sc[i].ng; k++) set_free(&q->sc[i].g[k].s);
    free(q->sc);
    for (int i = 0; i < q->nv; i++) value_free(&q->v[i].seen);
    for (int i = 0; i < CMDS; i++) set_free(&q->q[i].s);
    set_free(&q->last_cmd);
    for (int i = 0; i < q->npast; i++) for (int k = 0; k < q->past[i].n; k++) set_free(&q->past[i].u[k].s);
    free(q->past);
    for (int i = 0; i < q->nout; i++) state_free(&q->out[i]);
    for (int i = 0; i < q->ngain; i++) SDL_free(q->gain[i].path);
    free(q->gain);
    for (int i = 0; i < 4; i++) free(q->part[i].p);
    memset(q, 0, sizeof *q);
}
static void seat(net *n, int p, netaddr a) {
    npeer *q = &n->p[p];
    peer_reset(q);
    q->on = true; q->a = a; q->heard_ms = SDL_GetTicks();
    q->ev_ack = n->evseq;                 // (the events after it came)
    n->in[p] = true;
}
static void unseat(net *n, int p) { peer_reset(&n->p[p]); n->in[p] = false; }

// ---- UDP: joining, leaving, pieces -------------------------------------------------------------------------------------

// who somebody is: a key of its machine's (Ed25519, made at the first need, kept in the player's folder: peer.key), told by what it signs; a
// name from it: "k7qm-3fda-9x0b"
static void id_text(const uint8_t pk[32], char out[16]) {
    uint8_t h[8];
    uint64_t v = 0;
    crypto_blake2b(h, sizeof h, pk, 32);
    for (int i = 0; i < 8; i++) v = v << 8 | h[i];
    int k = 0;
    for (int i = 0; i < 12; i++) { if (i && i % 4 == 0) out[k++] = '-'; out[k++] = "0123456789abcdefghjkmnpqrstvwxyz"[v >> 59]; v <<= 5; }
    out[k] = 0;
}
static bool id_named(const char *name) {  // is that room's name such a one? (only its key may host it)
    if (strlen(name) != 14) return false;
    for (int i = 0; i < 14; i++) if (i % 5 == 4 ? name[i] != '-' : !strchr("0123456789abcdefghjkmnpqrstvwxyz", SDL_tolower((unsigned char)name[i]))) return false;
    return true;
}
static void id_make(net *n, bool own) {   // own: one just for this session (the pretend networks')
    static uint8_t kept[32]; static bool has;
    uint8_t seed[32];
    if (!own && !has) {
        char *dir = SDL_GetPrefPath("Replay2", "peer"), file[1100], hex[65] = "";
        size_t k = 0;
        SDL_snprintf(file, sizeof file, "%speer.key", dir ? dir : "");
        char *t = dir ? SDL_LoadFile(file, &k) : NULL;
        if (t && k >= 64) SDL_strlcpy(hex, t, sizeof hex);
        has = strlen(hex) == 64 && rv__unhex(hex, kept, 32);
        SDL_free(t);
        if (!has && review_random(kept, 32)) {
            has = true;
            rv__hex(kept, 32, hex);
            char text[200];
            SDL_snprintf(text, sizeof text, "%s\n# this computer's own key (Ed25519's seed), for playing online: others know it by what it signs. Give it to nobody\n", hex);
            if (!dir || !SDL_SaveFile(file, text, strlen(text))) SDL_Log("net: this computer's key can't be kept (%s): another one the next time", file);
        }
        SDL_free(dir);
    }
    if (own || !has) review_random(seed, 32); else memcpy(seed, kept, 32);
    crypto_ed25519_key_pair(n->sk, n->pk, seed);
    review_random(n->secret, 32);
}
static void add_hex(value *m, const uint8_t *b, int k) { char t[129]; rv__hex(b, k, t); value_push(m, value_str(t)); }
static void id_sign(net *n, value *m, const char *text) { uint8_t sig[64]; crypto_ed25519_sign(sig, n->sk, (const uint8_t *)text, strlen(text)); add_hex(m, n->pk, 32); add_hex(m, sig, 64); }   // the key, the signature
static bool id_check(const value *m, int i, const char *text, uint8_t pk[32]) {
    uint8_t sig[64];
    return rv__unhex(at_str(m, i), pk, 32) && rv__unhex(at_str(m, i + 1), sig, 64) && !crypto_ed25519_check(sig, pk, (const uint8_t *)text, strlen(text));
}
static void cookie_of(const uint8_t secret[32], netaddr a, uint32_t nonce, char out[33]) {   // what one at that address is asked to sign: made again when its answer comes, nothing kept before
    char at[64], t[100];
    uint8_t h[16];
    udp_text(a, at, sizeof at);
    SDL_snprintf(t, sizeof t, "%s %u", at, nonce);
    crypto_blake2b_keyed(h, sizeof h, secret, 32, (const uint8_t *)t, strlen(t));
    rv__hex(h, 16, out);
}

static void ctl_send(net *n, netaddr to, value *m) {   // "RPC2", a message
    mpbuf b = { 0 };
    mp__put(&b, "RPC2", 4);
    mp_write(&b, m);
    sock_send(&n->s, to, b.p, b.n);
    free(b.p);
    value_free(m);
}
static void add_addr(value *m, netaddr a) { if (a.six) add_hex(m, a.a6, 16); else add_num(m, a.ip); add_num(m, a.port); }   // (an IPv6 one: its 16 bytes, hex)
static netaddr at_addr(const value *m, int i) {
    netaddr a = { .ip = (uint32_t)at_num(m, i), .port = (uint16_t)at_num(m, i + 1) };
    if (i < m->count && m->items[i].kind == V_STR) { a.ip = 0; a.six = strlen(m->items[i].s) == 32 && rv__unhex(m->items[i].s, a.a6, 16); }
    return a;
}
enum { INTRO_PROBES = 9, GUESS = 12, STEP_MOST = 64 };   // (the introducer's ports after its own; how many of a router's next openings are tried; farther apart than that, it's no step)
static void on_intro(net *n, const value *m) {   // what the introducer says
    const char *t = at_str(m, 0);
    if (!strcmp(t, "you") && n->me == 1) {
        if (!n->met) { char at[64], said[200]; udp_text(at_addr(m, 1), at, sizeof at); SDL_snprintf(said, sizeof said, "room %s: from outside this is %s", n->room, at); net_say(n, said); }
        n->met = true;
    } else if (!strcmp(t, "taken") && n->me == 1) { net_say(n, "that room is somebody else's: another name"); n->room[0] = 0; }
    else if (!strcmp(t, "who") && n->me == 1) { SDL_strlcpy(n->cookie, at_str(m, 1), sizeof n->cookie); n->intro_ms = 0; }   // (a room named by a key: it wants it proved)
    else if (!strcmp(t, "intro") && n->me == 1) {   // (somebody comes, from one of these)
        uint32_t nonce = (uint32_t)at_num(m, 1);
        int k = 0;
        for (int i = 0; i < 8; i++) if (n->punch[i].till < n->punch[k].till) k = i;
        for (int i = 0; i < 8; i++) if (n->punch[i].till && n->punch[i].nonce == nonce) k = i;
        if (n->punch[k].nonce != nonce || !n->punch[k].till) {   // (new: where our router's openings have got to, now, for who comes to guess the next ones: before any is made for them)
            value a = message("probe");
            netaddr to = n->intro;
            to.port = (uint16_t)(to.port + 2 + n->probes++ % (INTRO_PROBES - 1));
            value_push(&a, value_str(n->room)); add_num(&a, n->token); add_num(&a, nonce);
            ctl_send(n, to, &a);
        }
        n->punch[k].n = 0; n->punch[k].nonce = nonce;
        for (int i = 2; i + 1 < m->count && n->punch[k].n < 24; i += 2) { netaddr a = at_addr(m, i); if (!a.port) continue; if (addr_none(&a)) { int port = a.port; a = n->intro; a.port = (uint16_t)port; } n->punch[k].a[n->punch[k].n++] = a; }
        n->punch[k].till = SDL_GetTicks() + 12000;
    } else if (n->state == NET_JOINING && !strcmp(t, "intro")) {
        n->met = true;
        for (int i = 2; i + 1 < m->count && n->nto < 64; i += 2) {
            netaddr a = at_addr(m, i);
            if (addr_none(&a)) { int port = a.port; a = n->intro; a.port = (uint16_t)port; }   // (a relay: the introducer's own address)
            bool has = false;
            for (int k = 0; k < n->nto; k++) has = has || addr_is(n->to[k], a);
            if (!has && a.port) n->to[n->nto++] = a;
        }
    } else if (n->state == NET_JOINING && !strcmp(t, "nope")) { n->state = NET_ENDED; net_say(n, "no such room there"); }
}
static void probe(net *n, uint32_t number) {   // the same, to the introducer's next port: a router with an opening for each it sends to shows itself, and its step
    value m = message("probe");
    netaddr to = n->intro;
    to.port++;
    value_push(&m, value_str(n->room)); add_num(&m, number); add_num(&m, 0);
    ctl_send(n, to, &m);
}
static void intro_tick(net *n, Uint64 now) {   // told where we are; asked where the host is
    if (!n->room[0]) return;
    if (n->me == 1) {
        for (int i = 0; i < 8; i++) for (int k = 0; n->punch[i].till > now && k < n->punch[i].n; k++) { value m = message("punch"); ctl_send(n, n->punch[i].a[k], &m); }
        if (n->intro_ms && now - n->intro_ms < (n->met ? 5000u : 500u)) return;
        value m = message("reg");
        value_push(&m, value_str(n->room)); add_num(&m, n->token); add_addr(&m, sock_local(&n->s));
        add_addr(&m, n->map && n->map->open && !ip_private(n->map->got.ip) ? n->map->got : (netaddr){ 0 });
        add_addr(&m, sock_local6(&n->s));
        if (n->cookie[0]) { char t[120]; SDL_snprintf(t, sizeof t, "replay2 room %s %s", n->room, n->cookie); id_sign(n, &m, t); }
        ctl_send(n, n->intro, &m);
        probe(n, n->token);
    } else if (n->state == NET_JOINING) {
        if (n->intro_ms && now - n->intro_ms < 500) return;
        n->relayed = now - n->began_ms > 3000;   // (nobody through in 3 s: a relay)
        value m = message(n->relayed ? "relay" : "meet");
        value_push(&m, value_str(n->room)); add_num(&m, n->nonce); add_addr(&m, sock_local(&n->s)); add_addr(&m, sock_local6(&n->s));
        ctl_send(n, n->intro, &m);
        probe(n, n->nonce);
    } else return;
    n->intro_ms = now;
}
static void hello(net *n, netaddr to, const char *cookie) {   // ["hello", the game, the protocol, a number of ours, the files' sum, to watch?, and once asked: what was asked, our key, its signature]
    value m = message("hello");
    value_push(&m, value_str(n->game)); add_num(&m, NET_PROTOCOL); add_num(&m, n->nonce); add_num(&m, n->sum); add_num(&m, n->watch);
    if (cookie && strlen(cookie) == 32) {
        char text[120];
        SDL_snprintf(text, sizeof text, "replay2 join %s %u", cookie, n->nonce);
        value_push(&m, value_str(cookie));
        id_sign(n, &m, text);
    }
    ctl_send(n, to, &m);
}
static void on_ctl(net *n, netaddr from, const value *m) {
    const char *t = at_str(m, 0);
    if (n->me == 1) {
        if (!strcmp(t, "hello")) {        // ["hello", the game, the protocol, a number of theirs]
            uint32_t nonce = (uint32_t)at_num(m, 3);
            char at[64], said[200];
            udp_text(from, at, sizeof at);
            if (SDL_strcasecmp(at_str(m, 1), n->game)) return;   // (another game's: its host answers)
            if (at_num(m, 2) != NET_PROTOCOL) { value r = message("no"); value_push(&r, value_str("another version of Replay\xc2\xb2")); add_num(&r, nonce); ctl_send(n, from, &r); return; }
            uint64_t now_ms = SDL_GetTicks();
            if ((uint32_t)at_num(m, 4) != n->sum && now_ms - n->summed > 1000) { n->summed = now_ms; n->sum = game_sum(n->w); }   // (a file saved since: what we run is what's there now)
            if ((uint32_t)at_num(m, 4) != n->sum) { value r = message("no"); value_push(&r, value_str("the game's files aren't the same as the host's (its systems, objects or data)")); add_num(&r, nonce); ctl_send(n, from, &r); return; }
            bool looks = at_num(m, 5) != 0;
            char cookie[33], text[120];
            uint8_t pk[32];
            cookie_of(n->secret, from, nonce, cookie);
            SDL_snprintf(text, sizeof text, "replay2 join %s %u", cookie, nonce);
            if (strcmp(at_str(m, 6), cookie) || !id_check(m, 7, text, pk)) { value r = message("who"); add_num(&r, nonce); value_push(&r, value_str(cookie)); ctl_send(n, from, &r); return; }   // (is it at that address, and who: nobody's seated before)
            int p = 0;
            for (int i = 2; i <= NET_SEATS; i++) if (n->p[i].on && n->p[i].nonce == nonce) {
                if (!addr_is(n->p[i].a, from)) return;   // (the same one asking by another of its addresses: it has its seat)
                p = i;                    // (its welcome was lost)
            }
            if (!p) {
                for (int i = looks ? NET_SEATS : NET_PLAYERS; i > (looks ? NET_PLAYERS : 1); i--) if (!n->p[i].on) p = i;
                if (!p) { value r = message("no"); value_push(&r, value_str(looks ? "too many are watching already" : "the game is full (it can be watched)")); add_num(&r, nonce); ctl_send(n, from, &r); return; }
                seat(n, p, from);
                n->p[p].nonce = nonce;
                memcpy(n->p[p].pk, pk, 32); n->p[p].known = true;
                char id[16];
                id_text(pk, id);
                if (looks) SDL_snprintf(said, sizeof said, "%s is watching, from %s", id, at); else SDL_snprintf(said, sizeof said, "player %d joined: %s, from %s", p, id, at);
                net_say(n, said);
            }
            value r = message("welcome");
            add_num(&r, p); add_num(&r, n->token); add_num(&r, nonce);
            SDL_snprintf(text, sizeof text, "replay2 host %u %d %u", nonce, p, n->token);
            id_sign(n, &r, text);
            ctl_send(n, from, &r);
        } else if (!strcmp(t, "seek") && !SDL_strcasecmp(at_str(m, 1), n->game)) {   // (somebody looks for hosts: net_look)
            int k = 0;
            for (int i = 1; i <= NET_PLAYERS; i++) k += n->in[i];
            value r = message("here");
            value_push(&r, value_str(n->game)); add_num(&r, k); add_num(&r, n->sum); add_num(&r, n->token & 0xffffff); add_num(&r, net_watchers(n));
            ctl_send(n, from, &r);
        } else if (n->room[0] && addr_is(from, n->intro)) on_intro(n, m);
        else if (!strcmp(t, "bye")) {
            for (int i = 2; i <= NET_SEATS; i++) if (n->p[i].on && addr_is(n->p[i].a, from) && (uint32_t)at_num(m, 1) == n->token) {
                char said[80], id[16];
                id_text(n->p[i].pk, id);
                if (i > NET_PLAYERS) SDL_snprintf(said, sizeof said, "%s stopped watching", id); else SDL_snprintf(said, sizeof said, "player %d left", i);
                unseat(n, i);
                net_say(n, said);
            }
        }
        return;
    }
    if (n->room[0] && addr_is(from, n->intro)) { on_intro(n, m); return; }
    if (n->state == NET_JOINING && n->room[0] && !strcmp(t, "punch") && n->nto < 64) {   // (its router gave it another port for us: there)
        bool has = false;
        for (int i = 0; i < n->nto; i++) has = has || addr_is(n->to[i], from);
        if (!has) n->to[n->nto++] = from;
        return;
    }
    if (n->state == NET_JOINING && !strcmp(t, "who") && (uint32_t)at_num(m, 1) == n->nonce) { hello(n, from, at_str(m, 2)); return; }   // (the host asks who we are)
    if (n->state == NET_JOINING && !strcmp(t, "welcome") && (uint32_t)at_num(m, 3) == n->nonce) {
        int p = (int)at_num(m, 1);
        char text[120], id[16];
        uint8_t pk[32];
        SDL_snprintf(text, sizeof text, "replay2 host %u %d %u", n->nonce, p, (uint32_t)at_num(m, 2));
        if (p < 2 || p > NET_SEATS || (p > NET_PLAYERS) != n->watch || !id_check(m, 4, text, pk)) return;
        n->me = p; n->token = (uint32_t)at_num(m, 2); n->state = NET_ON;
        seat(n, 1, from);
        memcpy(n->p[1].pk, pk, 32); n->p[1].known = true;
        n->in[p] = true;
        char at[64], said[200];
        udp_text(from, at, sizeof at);
        id_text(pk, id);
        if (n->watch) SDL_snprintf(said, sizeof said, "watching %s (%s)", at, id); else SDL_snprintf(said, sizeof said, "joined %s (%s) as player %d", at, id, p);
        net_say(n, said);
    } else if (n->state == NET_JOINING && !strcmp(t, "no") && (uint32_t)at_num(m, 2) == n->nonce) { n->state = NET_ENDED; net_say(n, at_str(m, 1)); }
    else if (n->state == NET_ON && !strcmp(t, "bye") && addr_is(from, n->p[1].a) && (uint32_t)at_num(m, 1) == n->token) { n->state = NET_ENDED; net_say(n, at_num(m, 2) ? "the host took you out" : "the host left"); }
}
static void on_piece(net *n, netaddr from, const uint8_t *d, int len) {
    uint32_t token = (uint32_t)d[4] << 24 | (uint32_t)d[5] << 16 | (uint32_t)d[6] << 8 | d[7];
    int p = d[8], id = d[9] << 8 | d[10], i = d[11], count = d[12];
    if (n->state != NET_ON || token != n->token || p < 1 || p > NET_SEATS || !n->p[p].on || !addr_is(n->p[p].a, from) || !count || i >= count) return;
    npeer *q = &n->p[p];
    if (count == 1) { on_bytes(n, p, d + 13, len - 13); return; }
    if (len - 13 > PIECE || (i < count - 1 && len - 13 != PIECE)) return;
    int at = -1, old = 0;
    for (int k = 0; k < 4; k++) { if (q->part[k].p && q->part[k].id == id && q->part[k].count == count) at = k; if (!q->part[k].p || (q->part[old].p && q->part[k].at < q->part[old].at)) old = k; }
    if (at < 0) {
        at = old;
        free(q->part[at].p);
        memset(&q->part[at], 0, sizeof q->part[at]);
        q->part[at].p = malloc((size_t)count * PIECE);
        q->part[at].id = id; q->part[at].count = count; q->part[at].at = SDL_GetTicks();
    }
    if (q->part[at].have[i]) return;
    q->part[at].have[i] = 1; q->part[at].len[i] = len - 13;
    memcpy(q->part[at].p + i * PIECE, d + 13, (size_t)(len - 13));
    if (++q->part[at].got < count) return;
    uint8_t *all = q->part[at].p;
    int total = (count - 1) * PIECE + q->part[at].len[count - 1];
    q->part[at].p = NULL;
    on_bytes(n, p, all, total);
    free(all);
}
static void receive(net *n) {
    if (n->sim) {
        int from, len;
        for (uint8_t *p; (p = sim__recv(n->sim, n->me, &from, &len)); free(p)) on_bytes(n, from, p, len);
        return;
    }
    static uint8_t d[2048];
    netaddr from;
    for (int k = 0, len; k < 2000 && (len = sock_recv(&n->s, &from, d, sizeof d)) >= 0; k++) {
        if (len > 13 && !memcmp(d, "RPD2", 4)) on_piece(n, from, d, len);
        else if (len > 4 && !memcmp(d, "RPC2", 4)) { value m; if (mp_read(d + 4, len - 4, &m)) { on_ctl(n, from, &m); value_free(&m); } }
    }
    if (n->map && map_tick(n->map)) {
        char said[260], at[64];
        udp_text(n->map->got, at, sizeof at);
        if (!n->map->open) SDL_snprintf(said, sizeof said, "the router didn't open the port: %s", n->map->why);
        else SDL_snprintf(said, sizeof said, "the router opened the port (%s): from outside, join %s%s", MAP_HOW[n->map->how], at, ip_private(n->map->got.ip) ? " (but that isn't an internet address: there's another router before it)" : "");
        net_say(n, said);
    }
    Uint64 now = SDL_GetTicks();
    static Uint64 punched;
    if (n->room[0] && (n->me != 1 || now - punched > 50 || n->s.i)) { punched = now; intro_tick(n, now); }
    if (n->state == NET_JOINING && now - n->asked_ms > (n->room[0] ? 100u : 250u)) {
        n->asked_ms = now;
        for (int i = 0; i < n->nto; i++) hello(n, n->to[i], NULL);
        if (now - n->began_ms > 10000) { n->state = NET_ENDED; net_say(n, "nobody answered: is the game hosted there? (a firewall may ask on the host's computer)"); }
    }
    for (int p = 1; p <= NET_SEATS; p++) {
        if (!n->p[p].on || now - n->p[p].heard_ms < 6000) continue;   // (6 s of silence: gone)
        if (n->me != 1) { n->state = NET_ENDED; net_say(n, "the host doesn't answer any more"); return; }
        char said[80];
        SDL_snprintf(said, sizeof said, "%s %d is gone (nothing heard for 6 s)", p > NET_PLAYERS ? "watcher" : "player", p > NET_PLAYERS ? p - NET_PLAYERS : p);
        unseat(n, p);
        net_say(n, said);
    }
}

// ---- theirs, in our world ------------------------------------------------------------------------------------------------

static double limit_of(const value *snap, const char *key) {   // (a number: any field; { x: 100 }: that one)
    if (snap && snap->kind == V_OBJ) snap = key ? value_get(snap, key) : NULL;
    return snap && snap->kind == V_NUM ? snap->n : -1;
}
static value correct(const value *cur, const value *past, const value *want, double k, const value *snap, const char *key) {   // now's + k * (the owner's - our guess then)
    if (want->kind == V_NUM) {
        if (!cur || !past || cur->kind != V_NUM || past->kind != V_NUM) return value_num(want->n);
        double most = limit_of(snap, key), d = want->n - past->n;
        if (most >= 0 && fabs(d) > most) k = 1;
        return value_num(d == 0 ? cur->n : cur->n + d * k);
    }
    if (want->kind == V_OBJ || want->kind == V_LIST) {
        value o = want->kind == V_OBJ ? value_obj() : value_list();
        for (int i = 0; i < want->count; i++) {
            const char *f = want->kind == V_OBJ ? want->keys[i] : key;
            const value *c = NULL, *p = NULL;
            if (want->kind == V_OBJ) { c = cur ? value_get(cur, f) : NULL; p = past ? value_get(past, f) : NULL; }
            else { c = cur && cur->kind == V_LIST && i < cur->count ? &cur->items[i] : NULL; p = past && past->kind == V_LIST && i < past->count ? &past->items[i] : NULL; }
            value v = correct(c, p, &want->items[i], k, snap, f);
            if (want->kind == V_OBJ) value_set(&o, f, v); else value_push(&o, v);
        }
        return o;
    }
    return value_copy(cur && past && value_equal(past, want) ? cur : want);
}
static value blend(const value *a, const value *b, double f, const value *snap, const char *key) {
    if (b->kind == V_NUM && a && a->kind == V_NUM) {
        double most = limit_of(snap, key);
        return value_num(most >= 0 && fabs(b->n - a->n) > most ? b->n : a->n + (b->n - a->n) * f);
    }
    if (b->kind == V_OBJ || b->kind == V_LIST) {
        value o = b->kind == V_OBJ ? value_obj() : value_list();
        for (int i = 0; i < b->count; i++) {
            if (b->kind == V_OBJ) value_set(&o, b->keys[i], blend(a ? value_get(a, b->keys[i]) : NULL, &b->items[i], f, snap, b->keys[i]));
            else value_push(&o, blend(a && a->kind == V_LIST && i < a->count ? &a->items[i] : NULL, &b->items[i], f, snap, key));
        }
        return o;
    }
    return value_copy(b);
}
static nset part_of(const nset *s, const char *root) { nset o = { 0 }; for (int i = 0; i < s->n; i++) if (under(s->r[i]->key, s->r[i]->plen, root)) { s->r[i]->refs++; set_push(&o, s->r[i]); } return o; }
static nset blended(const nset *a, const nset *b, double f, const value *snap) {   // b's nodes, their numbers between
    nset o = { 0 };
    for (int i = 0; i < b->n; i++) {
        const netrow *x = set_find(a, b->r[i]->key);
        if (!x || x == b->r[i] || value_equal(&x->v, &b->r[i]->v)) { b->r[i]->refs++; set_push(&o, b->r[i]); }
        else set_push(&o, row_new(b->r[i]->key, blend(&x->v, &b->r[i]->v, f, snap, NULL)));
    }
    return o;
}
static nset corrected(const nset *cur, const nset *past, const nset *want, double k, const value *snap) {
    nset o = { 0 };
    for (int i = 0; i < want->n; i++) {
        netrow *w = want->r[i], *c = set_find(cur, w->key);
        const netrow *p = set_find(past, w->key);
        if (c && p && value_equal(&p->v, &w->v)) { c->refs++; set_push(&o, c); }
        else if (!strcmp(row_kind(w), "replicate")) { w->refs++; set_push(&o, w); }
        else set_push(&o, row_new(w->key, correct(c ? &c->v : NULL, p ? &p->v : NULL, &w->v, k, snap, NULL)));
    }
    return o;
}

static void load_cmd(net *n, int player, const nset *s) {   // a command's keys into its player's input nodes (its own only)
    int nr = 0;
    roots_of(n, world_root(n->w), ROOTS_OF, &nr, ROOTS);
    for (int i = 0; i < nr; i++) {
        const value *t = tag_of(n, ROOTS_OF[i]);
        char root[1200];
        if (!world_alive(n->w, ROOTS_OF[i]) || !tag_on(t, "cmd") || tag_by(t) != player) continue;
        world_path(n->w, ROOTS_OF[i], root, sizeof root);
        put(n, root, s, false);
    }
}
static void apply_cmds(net *n) {          // (the host) each player's next one, for the next tick: one a tick; far behind, on to the newest but
    for (int p = 2; p <= NET_PLAYERS; p++) {   // two; a gap that stays, skipped
        npeer *q = &n->p[p];
        if (!q->on || !q->qmax) continue;
        int k = q->loaded + 1;
        if (!q->loaded || q->qmax - k > 8) k = SDL_max(1, q->qmax - 2);
        if (q->q[k % CMDS].seq != k && q->qmax > k && ++q->stall > 3) for (int i = k; i <= q->qmax; i++) if (q->q[i % CMDS].seq == i) { k = i; break; }
        ncmd *c = &q->q[k % CMDS];
        if (c->seq != k) continue;
        load_cmd(n, p, &c->s);
        set_free(&q->last_cmd);
        q->last_cmd = set_copy(&c->s);
        q->has_cmd = true; q->loaded = k; q->stall = 0;
    }
}

static nscope *scope_of(npeer *q, const char *root) {
    for (int i = 0; i < q->nsc; i++) if (!strcmp(q->sc[i].root, root)) return &q->sc[i];
    q->sc = realloc(q->sc, sizeof *q->sc * (size_t)(q->nsc + 1));
    nscope *s = &q->sc[q->nsc++];
    memset(s, 0, sizeof *s);
    SDL_strlcpy(s->root, root, sizeof s->root);
    s->fixed = -1;
    return s;
}
static void guesses_free(nscope *s) { for (int i = 0; i < s->ng; i++) set_free(&s->g[i].s); s->ng = 0; }

static void predicted(net *n, npeer *q, nscope *s, double made, const nset *want, const value *tag) {   // made: when, by its owner's clock
    node_h h = world_at(n->w, s->root);
    if (!h.idx || s->fixed < 0) { put(n, s->root, want, true); guesses_free(s); s->fixed = made; s->fixed_t = n->now; return; }   // (the first: as it is)
    if (s->ng == GUESSES) { set_free(&s->g[0].s); memmove(s->g, s->g + 1, sizeof *s->g * (GUESSES - 1)); s->ng--; }
    s->g[s->ng++] = (nguess){ n->now, captured(n, h) };
    if (s->fixed == made) return;
    // when the owner made it, on our clock: its time, the clocks' offset, less the trip that's in it
    double lag = rep_num(tag, "lag", -1);
    double at = lag >= 0 ? n->now - lag : q->has_off && q->has_rtt ? made + q->off - q->rtt_min / 2 : n->now - q->rtt / 2;
    int past = -1;
    for (int i = 0; i < s->ng; i++) if (s->g[i].t <= at + 1e-9) past = i;
    if (past < 0) { if (s->ng == GUESSES) { put(n, s->root, want, true); guesses_free(s); s->fixed = made; } return; }
    double smooth = rep_num(tag, "smooth", 0.1), k = smooth > 0 ? SDL_min(1.0, (n->now - s->fixed_t) / smooth) : 1;
    const value *snap = tag_get(tag, "snap");
    nset then = s->g[past].s;
    for (int i = past + 1; i < s->ng; i++) { nset o = corrected(&s->g[i].s, &then, want, k, snap); set_free(&s->g[i].s); s->g[i].s = o; }   // (every guess since: by as much)
    nset fixed = corrected(&then, &then, want, k, snap);
    if (past == s->ng - 1) put(n, s->root, &fixed, true);
    else put(n, s->root, &s->g[s->ng - 1].s, true);
    set_free(&then);
    s->g[past].s = fixed;
    for (int i = 0; i < past; i++) set_free(&s->g[i].s);   // (those before: never compared again)
    memmove(s->g, s->g + past, sizeof *s->g * (size_t)(s->ng -= past));
    s->fixed = made; s->fixed_t = n->now;
}
static void enforce(net *n) {
    for (int from = 1; from <= NET_PLAYERS; from++) {
        npeer *q = &n->p[from];
        if (!q->on || !q->nh) continue;
        netstate *st = &q->h[q->nh - 1];
        for (int i = 0; i < q->nsc; i++) q->sc[i].seen = false;
        for (int i = 0; i < st->s.n; i++) {   // (each scope: its root has the tag)
            const netrow *tr = st->s.r[i];
            if (strcmp(row_kind(tr), "replicate") || tr->plen >= 255) continue;
            const value *tag = &tr->v;
            int by = owner(n, tag);
            if (n->me == 1 ? by != from : by == n->me) continue;   // (the host takes a player's own only; ours: ours)
            if (n->me != 1 && tag_on(tag, "cmd")) continue;
            char root[256];
            SDL_snprintf(root, sizeof root, "%.*s", tr->plen, tr->key);
            if (n->me == 1) { node_h h = world_at(n->w, root); const value *here = h.idx ? tag_of(n, h) : NULL; if (!here || owner(n, here) != from || tag_on(here, "cmd")) continue; }   // (as our world says, not theirs)
            nscope *s = scope_of(q, root);
            s->seen = true;
            nset want = part_of(&st->s, root);
            bool driven = rep_num(tag, "input", 0) == n->me && n->me != 1, predict = !driven && tag_on(tag, "predict"), interp = !driven && !predict && tag_on(tag, "interp");
            double lag = rep_num(tag, "lag", q->rtt / 2), delay = rep_num(tag, "delay", 0.1), shows = st->at;
            double made = held_at(st, root);   // (a decision pending, or its own rate: from before: not a new state of it)
            if (made < 0) made = st->at;
            s->moves = driven || predict || interp;
            if (driven) {                 // our keys drive it: the host's, and our commands since the one it had used, again
                if (s->fixed != made) {
                    put(n, root, &want, true);
                    bool any = false;
                    for (int k = SDL_max(st->ack + 1, n->tick - CMDS + 2); k <= n->tick; k++) {
                        ncmd *c = &n->cmds[k % CMDS];
                        if (c->seq != k) continue;
                        load_cmd(n, n->me, &c->s);
                        node_h h = world_at(n->w, root);
                        if (h.idx) code_rerun(n->c, h, c->dt);
                        any = true;
                    }
                    if (any) load_cmd(n, n->me, &n->cmds[n->tick % CMDS].s);
                    s->fixed = made;
                }
                shows = q->has_off ? n->now - q->off + lag : st->at;
            } else if (predict) {
                predicted(n, q, s, made, &want, tag);
                shows = q->has_off ? n->now - q->off + lag : st->at;
            } else if (interp && q->has_off) {
                double at = n->now - q->off - delay;   // their time, a little ago: between the two states around it
                int a = q->nh - 1;
                while (a > 0 && q->h[a].at > at) a--;
                nset sa = part_of(&q->h[a].s, root);
                if (a + 1 < q->nh && q->h[a + 1].at > q->h[a].at) {
                    nset sb = part_of(&q->h[a + 1].s, root), o = blended(&sa, &sb, SDL_clamp((at - q->h[a].at) / (q->h[a + 1].at - q->h[a].at), 0.0, 1.0), tag_get(tag, "snap"));
                    put(n, root, sb.n ? &o : &want, true);
                    set_free(&sb); set_free(&o);
                } else put(n, root, sa.n ? &sa : &want, true);
                set_free(&sa);
                shows = SDL_max(q->h[0].at, at);
                s->fixed = made;
            } else { put(n, root, &want, true); s->fixed = made; }
            if (!predict) guesses_free(s);
            s->showed = s->shows > 0 ? s->shows : shows;   // (what the next tick sees; what we send next came of the one before)
            s->shows = shows;
            set_free(&want);
        }
        for (int i = 0; i < q->nsc; i++) if (!q->sc[i].seen) {   // (its owner's no more, or gone: its nodes too)
            node_h h = world_at(n->w, q->sc[i].root);
            const value *t = h.idx ? tag_of(n, h) : NULL;
            char key[300];
            SDL_snprintf(key, sizeof key, "%s%c", q->sc[i].root, NSEP);
            if (n->me != 1 && t && owner(n, t) != n->me && !set_find(&st->s, key)) world_remove(n->w, h);
            guesses_free(&q->sc[i]);
            q->sc[i] = q->sc[--q->nsc];
            i--;
        }
    }
}
// (the host) the nodes others' commands drive, by the command they ran on: as_seen judges by them
static void remember(net *n) {
    if (n->me != 1) return;
    int nr = 0;
    roots_of(n, world_root(n->w), ROOTS_OF, &nr, ROOTS);
    for (int i = 0; i < nr; i++) {
        const value *t = tag_of(n, ROOTS_OF[i]);
        int p = (int)rep_num(t, "input", 0);
        if (p < 2 || p > NET_PLAYERS || !n->p[p].on || !n->p[p].used || owner(n, t) != 1) continue;
        npeer *q = &n->p[p];
        char path[1200];
        world_path(n->w, ROOTS_OF[i], path, sizeof path);
        npast *a = NULL;
        for (int k = 0; k < q->npast; k++) if (!strcmp(q->past[k].path, path)) a = &q->past[k];
        if (!a) { q->past = realloc(q->past, sizeof *q->past * (size_t)(q->npast + 1)); a = &q->past[q->npast++]; memset(a, 0, sizeof *a); SDL_strlcpy(a->path, path, sizeof a->path); }
        if (a->n && a->u[a->n - 1].seq == q->used) continue;
        if (a->n == PAST) { set_free(&a->u[0].s); memmove(a->u, a->u + 1, sizeof *a->u * (PAST - 1)); a->n--; }
        a->u[a->n++] = (nused){ q->used, captured(n, ROOTS_OF[i]) };
    }
}
static bool rows_to(const nset *s, const char *path, value *out) {   // a node's components: { kind: value }
    size_t len = strlen(path);
    bool any = false;
    *out = value_obj();
    for (int i = 0; i < s->n; i++) if ((size_t)s->r[i]->plen == len && !strncmp(s->r[i]->key, path, len)) { any = true; if (*row_kind(s->r[i])) value_set(out, row_kind(s->r[i]), value_copy(&s->r[i]->v)); }
    if (!any) value_free(out);
    return any;
}
static double seen_at(const nview *v, int number) {   // -1: it said nothing of it
    for (int i = 0; i + 1 < v->seen.count; i += 2) if (at_num(&v->seen, i) == number) return at_num(&v->seen, i + 1) / 10000;
    return -1;
}
bool net_as_seen(net *n, const char *path, double t, const char *ours, value *out) {
    *out = value_null();
    int number = root_number(ours);
    for (int p = 1; p <= NET_PLAYERS; p++) {
        npeer *q = &n->p[p];
        if (!q->on) continue;
        // when they were shown our time t: between two of their clocks
        const nview *a = NULL, *b = NULL;
        double f = 0;
        for (int i = 0; i + 1 < q->nv && !a; i++) {
            double x = seen_at(&q->v[i], number), y = seen_at(&q->v[i + 1], number);
            if (x >= 0 && x <= t && t <= y) { a = &q->v[i]; b = &q->v[i + 1]; f = y > x ? (t - x) / (y - x) : 1; }
        }
        for (int i = 0; i < q->npast; i++) {   // one of ours their commands drive: by their command then
            npast *u = &q->past[i];
            if (strcmp(u->path, path)) continue;
            if (!a) return false;
            double tick = a->tick + (b->tick - a->tick) * f;
            if (!u->n || u->u[u->n - 1].seq < SDL_ceil(tick - 1e-9)) return false;   // (it hasn't run here yet)
            for (int k = u->n - 1; k >= 0; k--) {
                if (u->u[k].seq > tick + 1e-9) continue;
                if (k + 1 >= u->n) return rows_to(&u->u[k].s, path, out);
                nset o = blended(&u->u[k].s, &u->u[k + 1].s, SDL_clamp((tick - u->u[k].seq) / (u->u[k + 1].seq - u->u[k].seq), 0.0, 1.0), NULL);
                bool ok = rows_to(&o, path, out);
                set_free(&o);
                return ok;
            }
            return false;
        }
        bool theirs = false;              // one they own: what they sent around then
        for (int i = 0; i < q->nsc; i++) theirs = theirs || under(path, (int)strlen(path), q->sc[i].root);
        if (!theirs) continue;
        if (!a || !q->nh) return false;
        double at = a->at + (b->at - a->at) * f;
        int k = q->nh - 1;
        while (k > 0 && q->h[k].at > at) k--;
        if (k + 1 >= q->nh) return rows_to(&q->h[k].s, path, out);
        nset o = blended(&q->h[k].s, &q->h[k + 1].s, SDL_clamp((at - q->h[k].at) / SDL_max(1e-9, q->h[k + 1].at - q->h[k].at), 0.0, 1.0), NULL);
        bool ok = rows_to(&o, path, out);
        set_free(&o);
        return ok;
    }
    return false;
}

// ---- the session's API ------------------------------------------------------------------------------------------------------

static void configure(net *n) {           // (each update: a system may change it)
    n->rate = 20; n->keys = 60; n->budget = 0;
    node_h h = world_at(n->w, "/config");
    int k = h.idx ? world_kind(n->w, "net", false) : -1;
    const value *v = k >= 0 && world_has(n->w, h, k) ? world_get_value(n->w, h, k) : NULL;
    if (!v) return;
    n->rate = SDL_clamp(rep_num(v, "rate", 20), 1.0, 120.0);
    n->keys = SDL_clamp(rep_num(v, "keys", 60), 5.0, 120.0);
    n->budget = (int)SDL_clamp(rep_num(v, "budget", 0), 0.0, 1e6);
}
void net_tick(net *n, double dt) {
    if (n->state != NET_ON) { net_pump(n); return; }
    configure(n);
    record_cmd(n, dt);
    for (int p = 1; p <= NET_PLAYERS; p++) n->p[p].used = n->p[p].loaded;   // (what the tick just run ran with)
    receive(n);
    if (n->state != NET_ON) return;
    if (n->me == 1) apply_cmds(n);
    enforce(n);
    if (n->now + 1e-9 >= n->next_send) { send_states(n); n->next_send = SDL_max(n->next_send + 1 / n->rate, n->now); }
    if (n->me == 1 || n->now + 1e-9 >= n->next_keys) { send_clocks(n); send_cmds(n); n->next_keys = SDL_max(n->next_keys + 1 / n->keys, n->now); }
    send_events(n);
    flush(n);
    remember(n);
    n->now += dt;
}
void net_pump(net *n) {
    receive(n);
    if (n->state == NET_ON && SDL_GetTicks() - n->asked_ms > 250) { n->asked_ms = SDL_GetTicks(); send_clocks(n); flush(n); }   // (still here)
}
static net *net__new(world *w, code *c, int me) {
    net *n = calloc(1, sizeof *n);
    n->p = calloc(NET_SEATS + 1, sizeof *n->p);
    n->w = w; n->c = c; n->me = me; n->state = NET_ON;
    n->in[me] = true;
    return n;
}
net *net_sim(world *w, code *c, netsim *s, int player) {
    net *n = net__new(w, c, player);
    n->sim = s;
    if (player == 1) for (int i = 2; i <= NET_SEATS; i++) { n->p[i].on = false; }
    else seat(n, 1, (netaddr){ 0, 0 });
    return n;
}
int net_port(const char *game, int i) {
    uint32_t h = 2166136261u;
    for (const char *s = "replay2:"; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    for (const char *s = game; *s; s++) h = (h ^ (uint8_t)SDL_tolower((unsigned char)*s)) * 16777619u;
    return 20000 + (int)((h % 12000) + (uint32_t)i);
}
static uint32_t net__random(void) {
    uint32_t r;
    if (review_random(&r, sizeof r)) return r | 1;
    Uint64 t = SDL_GetPerformanceCounter() ^ (SDL_GetTicksNS() << 20); return (uint32_t)SDL_rand_bits_r(&t) | 1; }
static int everyone(const char *game, netaddr *to) {   // the ports it's hosted at, on this network and this computer (24)
    uint32_t me = udp_localip(), all[] = { 0x7f000001, 0xffffffff, me ? me | 255 : 0 };
    int k = 0;
    for (int a = 0; a < 3; a++) for (int i = 0; all[a] && i < 8; i++) to[k++] = (netaddr){ all[a], (uint16_t)net_port(game, i) };
    return k;
}
// the game's files that make it what it is, added up (their line endings aside): the same number, the same game
static SDL_EnumerationResult SDLCALL sum__one(void *ud, const char *dir, const char *name) {
    uint32_t *sum = ud;
    char path[1400];
    SDL_PathInfo info;
    SDL_snprintf(path, sizeof path, "%s%s", dir, name);
    if (!SDL_GetPathInfo(path, &info)) return SDL_ENUM_CONTINUE;
    if (info.type == SDL_PATHTYPE_DIRECTORY) { SDL_EnumerateDirectory(path, sum__one, sum); return SDL_ENUM_CONTINUE; }
    const char *dot = strrchr(name, '.');
    if (!dot || (strcmp(dot, ".json5") && strcmp(dot, ".c2") && strcmp(dot, ".c") && strcmp(dot, ".h"))) return SDL_ENUM_CONTINUE;
    size_t n = 0;
    char *text = SDL_LoadFile(path, &n);
    uint32_t h = 2166136261u;
    for (const char *p = name; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    for (size_t i = 0; text && i < n; i++) if (text[i] != '\r') h = (h ^ (uint8_t)text[i]) * 16777619u;
    SDL_free(text);
    *sum += h * 2654435761u;
    return SDL_ENUM_CONTINUE;
}
static uint32_t game_sum(world *w) {
    static const char *const parts[] = { "systems", "lib", "classes", "objects", "data" };
    uint32_t sum = 0;
    for (int i = 0; i < 5; i++) { char d[1200]; SDL_snprintf(d, sizeof d, "%s/%s", world_dir(w), parts[i]); SDL_EnumerateDirectory(d, sum__one, &sum); }
    return sum & 0x7fffffff;
}
static bool room_at(net *n, const char *text, char *err, int errcap) {   // "den@1.2.3.4": a room, its introducer
    const char *at = strrchr(text, '@');
    char host[200];
    if (at == text && n->me == 1) { id_text(n->pk, n->room); }   // ("@1.2.3.4": a room by our own name, nobody else's)
    else if (!at || at == text || at - text > 60) { SDL_snprintf(err, (size_t)errcap, "a room is as den@1.2.3.4"); return false; }
    if (at > text) SDL_snprintf(n->room, sizeof n->room, "%.*s", (int)(at - text), text);
    int port = 0;
    bool ok = addr_split(at + 1, host, sizeof host, &port) && udp_resolve(host, &n->intro);
    if (!port) port = net_port("introducer", 0);
    if (!ok) { n->room[0] = 0; SDL_snprintf(err, (size_t)errcap, "no such address: %s", at + 1); return false; }
    n->intro.port = (uint16_t)port;
    return true;
}
// somebody came in (editor/join.sfx beside the program: the sfxr plugin edits it; without it, the same built in), somebody left
// (the same, an octave lower). Looked at each frame by whoever draws: n, or NULL with no session
int net_chimes(net *n) {                  // -> 1 came, -1 left, 0 nothing
    static unsigned was;                  // (who was in, a bit each)
    unsigned now = 0;
    if (n && n->state == NET_ON) for (int i = 1; i <= NET_PLAYERS; i++) if (net_in(n, i)) now |= 1u << i;
    unsigned in = now & ~was, out = was & ~now;
    bool alone = now == 2u || (!now && was == 2u);   // (hosting began, or ended, with nobody else)
    was = now;
    if (alone && !(out & ~2u)) return 0;
    if (!in && !out) return 0;
    static float *s;
    static int ns;
    static SDL_Time read;
    char file[1100], err[200];
    SDL_PathInfo info = { 0 };
    SDL_snprintf(file, sizeof file, "%seditor/join.sfx", SDL_GetBasePath() ? SDL_GetBasePath() : "");
    bool has = SDL_GetPathInfo(file, &info);
    if (!s || (has && info.modify_time != read)) {
        sfxr_params p;
        sfxr_defaults(&p);
        if (!has || !sfxr_load(&p, file, err, sizeof err)) sfxr_parse(&p, "{ wave: 2, base_freq: 0.42, arp_mod: 0.38, arp_speed: 0.62, env_sustain: 0.16, env_punch: 0.3, env_decay: 0.38, lpf_freq: 1, volume: 0.5 }", err, sizeof err);
        free(s);
        s = NULL;
        ns = sfxr_render(&p, 1, 4, &s);
        read = info.modify_time;
    }
    if (ns > 0) audio_samples(s, ns, SFXR_RATE, 0.6f, 0, in ? 1.0f : 0.5f);
    return in ? 1 : -1;
}
static net *host_on(world *w, code *c, const char *game, int port, netinet *inet, int router, char *err, int errcap) {
    netsock s;
    bool ok = false;
    if (port || inet) ok = sock_open(&s, inet, router, port);
    else for (int i = 0; i < 8 && !ok; i++) ok = sock_open(&s, NULL, 0, net_port(game, i));   // (the first free: several on one computer)
    if (!ok) { SDL_snprintf(err, (size_t)errcap, "the port can't be opened (in use?)"); return NULL; }
    net *n = net__new(w, c, 1);
    n->s = s; n->has_s = true; n->token = net__random() & 0x7fffffff; n->sum = game_sum(w);
    id_make(n, inet != NULL);
    SDL_strlcpy(n->game, game, sizeof n->game);
    char at[64], said[200];
    udp_text(sock_local(&n->s), at, sizeof at);
    SDL_snprintf(said, sizeof said, "hosting %s at %s", game, at);
    net_say(n, said);
    return n;
}
net *net_host(world *w, code *c, const char *game, int port, char *err, int errcap) { return host_on(w, c, game, port, NULL, 0, err, errcap); }
net *net_host_inet(world *w, code *c, const char *game, netinet *inet, int router) { char err[64]; return host_on(w, c, game, 0, inet, router, err, sizeof err); }
bool net_open_port(net *n) { if (n->me != 1 || !n->has_s || n->s.i) return false; if (!n->map) n->map = map_new(udp_port(n->s.s)); return true; }
int net_port_open(net *n, char *at, int cap) {
    if (!n->map) return 0;
    if (n->map->open) udp_text(n->map->got, at, cap); else SDL_strlcpy(at, n->map->why, (size_t)cap);
    return n->map->open ? 2 : n->map->how ? 1 : -1;
}
bool net_via(net *n, const char *room, char *err, int errcap) { return n->me == 1 && n->has_s && room_at(n, room, err, errcap); }
static net *join_on(world *w, code *c, const char *game, const char *address, bool watch, netinet *inet, int router, char *err, int errcap) {
    net *n = net__new(w, c, 0);
    n->in[0] = false;
    n->state = NET_JOINING; n->watch = watch;
    id_make(n, inet != NULL);
    if (address && strchr(address, '@')) {
        if (!room_at(n, address, err, errcap)) { net_free(n); return NULL; }
    } else if (address && *address) {
        char host[256];
        int port;
        netaddr to;
        if (!addr_split(address, host, sizeof host, &port) || !udp_resolve(host, &to)) { SDL_snprintf(err, (size_t)errcap, "no such address: %s", address); net_free(n); return NULL; }
        for (int i = 0; i < (port ? 1 : 8); i++) { to.port = (uint16_t)(port ? port : net_port(game, i)); n->to[n->nto++] = to; }
    } else n->nto = everyone(game, n->to);
    if (!sock_open(&n->s, inet, router, 0)) { SDL_snprintf(err, (size_t)errcap, "no network here"); net_free(n); return NULL; }
    n->has_s = true; n->sum = game_sum(w);
    n->nonce = net__random() & 0x7fffffff; n->began_ms = SDL_GetTicks();
    SDL_strlcpy(n->game, game, sizeof n->game);
    return n;
}
net *net_join(world *w, code *c, const char *game, const char *address, char *err, int errcap) { return join_on(w, c, game, address, false, NULL, 0, err, errcap); }
net *net_watch(world *w, code *c, const char *game, const char *address, char *err, int errcap) { return join_on(w, c, game, address, true, NULL, 0, err, errcap); }
net *net_join_inet(world *w, code *c, const char *game, const char *room, netinet *inet, int router) { char err[64]; return join_on(w, c, game, room, false, inet, router, err, sizeof err); }

// ---- who hosts it on this network ----

struct netlook { netsock s; char game[64]; Uint64 asked; nethost h[16]; int n; uint32_t id[16]; };
netlook *net_look(const char *game) {
    netlook *l = calloc(1, sizeof *l);
    if (!sock_open(&l->s, NULL, 0, 0)) { free(l); return NULL; }
    SDL_strlcpy(l->game, game, sizeof l->game);
    return l;
}
void net_look_free(netlook *l) { if (l) { sock_close(&l->s); free(l); } }
int net_look_poll(netlook *l, const nethost **out) {
    Uint64 now = SDL_GetTicks();
    if (!l->asked || now - l->asked > 1000) {
        netaddr to[40];
        int k = everyone(l->game, to);
        value m = message("seek");
        value_push(&m, value_str(l->game));
        mpbuf b = { 0 };
        mp__put(&b, "RPC2", 4);
        mp_write(&b, &m);
        for (int i = 0; i < k; i++) sock_send(&l->s, to[i], b.p, b.n);
        free(b.p);
        value_free(&m);
        l->asked = now ? now : 1;
    }
    uint8_t d[1500];
    netaddr from;
    for (int len; (len = sock_recv(&l->s, &from, d, sizeof d)) >= 0; ) {
        value m;
        if (len < 5 || memcmp(d, "RPC2", 4) || !mp_read(d + 4, len - 4, &m)) continue;
        uint32_t id = (uint32_t)at_num(&m, 4);
        int k = 0;
        while (k < l->n && l->id[k] != id) k++;
        if (!strcmp(at_str(&m, 0), "here") && k < 16) {   // (the same by several of its addresses: once, not as this computer if it can be)
            if (k == l->n) { l->n++; l->h[k].address[0] = 0; }
            if (!l->h[k].address[0] || !strncmp(l->h[k].address, "127.", 4)) udp_text(from, l->h[k].address, sizeof l->h[k].address);
            l->id[k] = id; l->h[k].players = (int)at_num(&m, 2); l->h[k].watching = (int)at_num(&m, 5); l->h[k].seen = now;
        }
        value_free(&m);
    }
    for (int i = 0; i < l->n; i++) if (now - l->h[i].seen > 4000) { l->n--; l->h[i] = l->h[l->n]; l->id[i] = l->id[l->n]; i--; }   // (gone)
    *out = l->h;
    return l->n;
}

// ---- the introducer: rooms by name; it tells a host and who joins it where the other is, and passes their packets on when no
// ---- router lets them through. It runs where both reach it (an address on the internet)

typedef struct introom { char name[64]; uint32_t token; netaddr out, in, open, six, base; int step; bool proved; Uint64 heard; } introom;   // (open: the port its router opened; base, step: its router's last opening seen, and how far apart they are: 0, one for all)
typedef struct injoin { uint32_t nonce; char room[64]; netaddr out, in, six, base, relay; int step, asked; bool probed; Uint64 heard, told; } injoin;   // (one on its way to a room)
typedef struct inrelay { netsock s; uint32_t nonce; netaddr host, other; bool has_h, has_o; Uint64 used; int room; } inrelay;
struct netintro { netsock s, probe[INTRO_PROBES]; netinet *inet; introom r[256]; int nr; injoin j[64]; inrelay y[32]; uint8_t secret[32]; };
static netintro *intro_on(int port, netinet *inet) {
    netintro *t = calloc(1, sizeof *t);
    t->inet = inet;
    if (!sock_open(&t->s, inet, -1, port ? port : net_port("introducer", 0))) { free(t); return NULL; }
    for (int i = 0; i < INTRO_PROBES; i++) {   // (its next ports: who sends to both, from where each time)
        int at = (inet ? inet->b[t->s.box].a.port : udp_port(t->s.s)) + 1 + i;
        if (!sock_open(&t->probe[i], inet, -1, at)) { t->probe[i].s = t->probe[i].s6 = UDP_BAD; SDL_Log("introducer: port %d is taken: the openings of some routers won't be guessed", at); }
    }
    for (int i = 0; i < 32; i++) t->y[i].s.s = t->y[i].s.s6 = UDP_BAD;
    review_random(t->secret, sizeof t->secret);
    return t;
}
netintro *net_introducer(int port) { return intro_on(port, NULL); }
netintro *net_introducer_inet(netinet *i) { return intro_on(0, i); }
void net_introducer_at(netintro *t, char *out, int cap) { udp_text(sock_local(&t->s), out, cap); }
void net_introducer_free(netintro *t) { if (!t) return; for (int i = 0; i < 32; i++) if (t->y[i].used) sock_close(&t->y[i].s); for (int i = 0; i < INTRO_PROBES; i++) sock_close(&t->probe[i]); sock_close(&t->s); free(t); }
static void intro_say(netsock *s, netaddr to, value *m) {
    mpbuf b = { 0 };
    mp__put(&b, "RPC2", 4);
    mp_write(&b, m);
    sock_send(s, to, b.p, b.n);
    free(b.p);
    value_free(m);
}
static bool steps(int step) { return step && SDL_abs(step) <= STEP_MOST; }   // (a router whose next openings can be guessed)
static void reach(value *m, netaddr six, netaddr out, netaddr base, int step, netaddr open, netaddr in) {   // where one may be reached, the best first
    if (six.six) add_addr(m, six);        // (no router changes it)
    if (steps(step)) for (int k = 1; k <= GUESS; k++) {   // (its next openings: both make theirs in the same order, each to the other's, so they meet. Nothing else through the router before them)
        int port = base.port + step * k;
        if (port > 0 && port < 65536) { netaddr a = base; a.port = (uint16_t)port; add_addr(m, a); }
    }
    if (!addr_none(&open) && open.port) add_addr(m, open);
    if (!addr_none(&in)) add_addr(m, in);
    add_addr(m, out);
}
static void introduce(netintro *t, introom *r, injoin *j, bool host, bool joiner) {   // each told where the other is
    value a = message("intro"), b = message("intro");
    add_num(&a, j->nonce); add_num(&b, j->nonce);
    reach(&a, r->six, r->out, r->base, r->step, r->open, r->in);
    reach(&b, j->six, j->out, j->base, j->step, (netaddr){ 0 }, j->in);
    if (j->relay.port) { add_addr(&a, j->relay); add_addr(&b, j->relay); }
    if (joiner) intro_say(&t->s, j->out, &a); else value_free(&a);
    if (host) intro_say(&t->s, r->out, &b); else value_free(&b);
}
static introom *room_of(netintro *t, const char *name) { for (int i = 0; i < t->nr; i++) if (!SDL_strcasecmp(t->r[i].name, name)) return &t->r[i]; return NULL; }
void net_introducer_poll(netintro *t) {
    uint8_t d[2048];
    netaddr from;
    Uint64 now = SDL_GetTicks() + 1;
    for (int k = 0, len; k < 1000 && (len = sock_recv(&t->s, &from, d, sizeof d)) >= 0; k++) {
        value m;
        if (len < 5 || memcmp(d, "RPC2", 4) || !mp_read(d + 4, len - 4, &m)) continue;
        const char *what = at_str(&m, 0), *name = at_str(&m, 1);
        uint32_t num = (uint32_t)at_num(&m, 2);
        introom *r = room_of(t, name);
        if (!strcmp(what, "reg") && *name && strlen(name) < 64) {   // (a room is its host's while it's heard)
            char cookie[33], text[160], id[16] = "";
            uint8_t pk[32];
            bool proved = false;
            if (id_named(name)) {         // (a key's name: only who has it)
                cookie_of(t->secret, from, num, cookie);
                SDL_snprintf(text, sizeof text, "replay2 room %s %s", name, cookie);
                proved = id_check(&m, 9, text, pk);
                if (proved) id_text(pk, id);
                if (!proved || SDL_strcasecmp(id, name)) { value a = message("who"); value_push(&a, value_str(cookie)); intro_say(&t->s, from, &a); value_free(&m); continue; }
            }
            if (r && r->token != num && !proved) { value a = message("taken"); intro_say(&t->s, from, &a); }
            else if (r || t->nr < 256) {
                if (!r) { r = &t->r[t->nr++]; memset(r, 0, sizeof *r); SDL_strlcpy(r->name, name, sizeof r->name); char at[64]; udp_text(from, at, sizeof at); SDL_Log("introducer: room %s, hosted at %s", name, at); }
                if (!addr_is(r->out, from)) { r->step = 0; r->base = from; }
                r->token = num; r->out = from; r->in = at_addr(&m, 3); r->open = at_addr(&m, 5); r->six = at_addr(&m, 7); r->heard = now; r->proved = proved;
                value a = message("you");
                add_addr(&a, from);
                intro_say(&t->s, from, &a);
            }
        } else if (!strcmp(what, "meet") || !strcmp(what, "relay")) {
            if (!r) { value a = message("nope"); intro_say(&t->s, from, &a); value_free(&m); continue; }
            injoin *j = NULL, *old = &t->j[0];
            for (int i = 0; i < 64 && !j; i++) { if (t->j[i].heard && t->j[i].nonce == num) j = &t->j[i]; else if (t->j[i].heard < old->heard) old = &t->j[i]; }
            if (!j) { j = old; memset(j, 0, sizeof *j); j->nonce = num; SDL_strlcpy(j->room, name, sizeof j->room); j->out = j->base = from; }
            j->out = from; j->in = at_addr(&m, 3); j->six = at_addr(&m, 5); j->heard = now; j->asked++;
            if (what[0] == 'r') {         // (no way through: a port here for the two of them)
                int y = -1, spare = -1;
                for (int i = 0; i < 32; i++) { if (t->y[i].used && t->y[i].nonce == num) y = i; else if (!t->y[i].used && spare < 0) spare = i; }
                if (y < 0 && spare >= 0) {
                    netsock s;
                    if (sock_open(&s, t->inet, -1, 0)) { y = spare; memset(&t->y[y], 0, sizeof t->y[y]); t->y[y].s = s; t->y[y].nonce = num; t->y[y].used = now; t->y[y].host = r->out; t->y[y].other = from; SDL_Log("introducer: %s: a relay", name); }
                }
                if (y >= 0) { j->relay = sock_local(&t->y[y].s); if (!t->inet) j->relay.ip = 0; }   // (none: the introducer's own, as each of them has it)
            }
            if (j->probed || j->asked > 1) introduce(t, r, j, true, !steps(r->step) || j->asked > 1);   // (its probe is right behind: waited for)
        }
        value_free(&m);
    }
    for (int i = 0; i < INTRO_PROBES; i++) for (int k = 0, len; k < 1000 && (t->inet || t->probe[i].s != UDP_BAD) && (len = sock_recv(&t->probe[i], &from, d, sizeof d)) >= 0; k++) {
        value m;                          // ["probe", the room, whose (the host's token, a joiner's number), for whom]
        if (len < 5 || memcmp(d, "RPC2", 4) || !mp_read(d + 4, len - 4, &m)) continue;
        introom *r = !strcmp(at_str(&m, 0), "probe") ? room_of(t, at_str(&m, 1)) : NULL;
        uint32_t num = (uint32_t)at_num(&m, 2), whom = (uint32_t)at_num(&m, 3);
        injoin *j = NULL;
        for (int q = 0; r && q < 64; q++) if (t->j[q].heard && !SDL_strcasecmp(t->j[q].room, r->name) && t->j[q].nonce == (num == r->token ? whom : num)) j = &t->j[q];
        if (r && num == r->token && addr_same(&from, &r->out)) {
            if (!whom && !r->step) r->step = (int)from.port - (int)r->out.port;
            if (whom || !steps(r->step)) r->base = from;
            if (whom && j && steps(r->step)) introduce(t, r, j, false, true);   // (the host's next openings, as of now)
        } else if (r && j && addr_same(&from, &j->out) && !j->probed) {
            j->probed = true; j->base = from; j->step = (int)from.port - (int)j->out.port;
            introduce(t, r, j, true, !steps(r->step));
        }
        value_free(&m);
    }
    for (int i = 0; i < 64; i++) if (t->j[i].heard && now - t->j[i].heard > 15000) t->j[i].heard = 0;
    for (int i = 0; i < t->nr; i++) if (now - t->r[i].heard > 30000) { SDL_Log("introducer: room %s closed", t->r[i].name); t->r[i--] = t->r[--t->nr]; }
    for (int i = 0; i < 32; i++) {        // (a relay: whole packets, from one to the other; which is which by what they say first)
        inrelay *y = &t->y[i];
        if (!y->used) continue;
        for (int k = 0, len; k < 1000 && (len = sock_recv(&y->s, &from, d, sizeof d)) >= 0; k++) {
            value m = value_null();
            if (len > 4 && !memcmp(d, "RPC2", 4)) mp_read(d + 4, len - 4, &m);
            bool punch = !strcmp(at_str(&m, 0), "punch");
            if (!addr_same(&from, &y->host) && !addr_same(&from, &y->other)) { value_free(&m); continue; }   // (only the two it's for)
            if (punch) { y->host = from; y->has_h = true; }
            else if (!strcmp(at_str(&m, 0), "hello") && !y->has_o) { y->other = from; y->has_o = true; }
            value_free(&m);
            if (punch) continue;
            if (y->has_h && y->has_o && addr_is(from, y->host)) { sock_send(&y->s, y->other, d, len); y->used = now; }
            else if (y->has_h && y->has_o && addr_is(from, y->other)) { sock_send(&y->s, y->host, d, len); y->used = now; }
        }
        if (now - y->used > 60000) { sock_close(&y->s); y->used = 0; }
    }
}
void net_free(net *n) {
    if (!n) return;
    for (int p = 1; p <= NET_SEATS; p++) {
        if (n->p[p].on && n->has_s) for (int k = 0; k < 3; k++) { value m = message("bye"); add_num(&m, n->token); ctl_send(n, n->p[p].a, &m); }   // (three: one may be lost)
        peer_reset(&n->p[p]);
        free(n->m[p].p);
    }
    if (n->has_s) sock_close(&n->s);
    state_free(&n->last);
    free(n->no);
    map_free(n->map);
    for (int i = 0; i < CMDS; i++) set_free(&n->cmds[i].s);
    for (int i = 0; i < n->nev; i++) { SDL_free(n->ev[i].name); SDL_free(n->ev[i].data); }
    set_free(&n->cache); set_free(&n->held);
    free(n->p);
    free(n);
}
void net_sim_seat(net *n, int player, bool in) {   // (the pretend network's host: somebody comes, goes)
    if (n->me != 1 || player < 2 || player > NET_SEATS) return;
    if (in) seat(n, player, (netaddr){ 0, 0 }); else unseat(n, player);
}
bool net_kick(net *n, int player) {
    if (n->me != 1 || player < 2 || player > NET_SEATS || !n->p[player].on) return false;
    if (n->has_s) for (int k = 0; k < 3; k++) { value m = message("bye"); add_num(&m, n->token); add_num(&m, 1); ctl_send(n, n->p[player].a, &m); }
    unseat(n, player);
    return true;
}
int net_state(net *n) { return n->state; }
int net_me(net *n) { return n->me; }
bool net_watching(net *n) { return n->watch || n->me > NET_PLAYERS; }
int net_watchers(net *n) { int k = 0; for (int i = NET_PLAYERS + 1; i <= NET_SEATS; i++) k += n->p[i].on; return k; }
bool net_seated(net *n, int seat) { return seat >= 1 && seat <= NET_SEATS && (seat <= NET_PLAYERS ? n->in[seat] : n->p[seat].on || seat == n->me); }
bool net_id(net *n, int seat, char *out, int cap) {
    const uint8_t *pk = seat == n->me || seat == 0 ? n->pk : seat >= 1 && seat <= NET_SEATS && n->p[seat].on && n->p[seat].known ? n->p[seat].pk : NULL;
    if (!pk || !n->has_s) { if (cap) *out = 0; return false; }
    char id[16];
    id_text(pk, id);
    SDL_strlcpy(out, id, (size_t)cap);
    return true;
}
bool net_in(net *n, int player) { return player >= 1 && player <= NET_PLAYERS && n->in[player]; }
bool net_owns(net *n, node_h h) {
    for (; h.idx; h = world_parent(n->w, h)) {
        const value *t = tag_of(n, h);
        if (t) return owner(n, t) == n->me;
        if (h.idx == world_root(n->w).idx) break;
    }
    return true;
}
double net_now(net *n) { return n->now; }
double net_rtt(net *n, int player) { return player >= 1 && player <= NET_SEATS ? n->p[player].rtt : 0; }
void net_status(net *n, char *out, int cap) {
    if (n->state == NET_JOINING) SDL_snprintf(out, (size_t)cap, "joining %s...", n->game);
    else if (n->state == NET_ENDED) SDL_snprintf(out, (size_t)cap, "%s", n->why);
    else if (net_watching(n)) SDL_snprintf(out, (size_t)cap, "watching, %.0f ms", n->p[1].rtt * 1000);
    else if (n->me != 1) SDL_snprintf(out, (size_t)cap, "player %d, %.0f ms", n->me, n->p[1].rtt * 1000);
    else {
        int k = 0;
        for (int i = 1; i <= NET_PLAYERS; i++) k += n->in[i];
        char at[64] = "";
        static uint32_t ip; static Uint64 asked;
        if (n->has_s && (!asked || SDL_GetTicks() - asked > 5000)) { asked = SDL_GetTicks() | 1; ip = udp_localip(); }
        if (n->has_s) udp_text(n->s.i ? sock_local(&n->s) : (netaddr){ ip, (uint16_t)udp_port(n->s.s) }, at, sizeof at);
        char looking[40] = "";
        if (net_watchers(n)) SDL_snprintf(looking, sizeof looking, ", %d watching", net_watchers(n));
        if (n->room[0]) SDL_snprintf(out, (size_t)cap, "hosting room %s, and at %s, %d player%s%s", n->room, at, k, k == 1 ? "" : "s", looking);
        else SDL_snprintf(out, (size_t)cap, "hosting at %s, %d player%s%s", at, k, k == 1 ? "" : "s", looking);
    }
}
#undef NSEP
#undef UDP_BAD
#undef UDP_API
#undef UDP_LEVEL
#undef UDP_BROADCAST
#undef UDP_CLOSE
