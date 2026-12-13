// net.h: a game played by several (docs/NETWORK.md): up to four players, player 1 the host (Replay's model).
//
//   A node's `replicate` component says whose it is and how the others see it (its children go with it):
//     true            the host's; the others show its last state
//     N, { by: N }    player N's while it plays, else the host's
//     predict: true   everyone simulates it; the owner's states correct the guess (smooth: 0.1 s, snap: a jump)
//     interp: true    shown a little late (delay: 0.1 s), moving between the owner's states
//     cmd: true       an input node: sent to the host as numbered commands, one a tick
//     input: N        (the host's) player N's commands drive it: that player predicts and reconciles it
//     hold: true      not sent while set
//     rate: 2         its own states a second
//     priority: 3     with a budget, goes first and more often (1)
//   What isn't tagged isn't sent: each player's own systems make it. Everyone has the game's folder.
//   config/net.json5: { rate: 20 (states a second), keys: 60 (commands a second), budget: 0 (bytes of states
//   to a player a send; 0: no limit) }.
//
//   Packets are MessagePack: data only, checked as it's read. States are deltas from the last one the other has.
#pragma once
#include "world.h"
#include "code.h"
#include <stdint.h>

// ---- MessagePack (value.h's values; for packets) ----
typedef struct mpbuf { uint8_t *p; int n, cap; } mpbuf;
void mp_write(mpbuf *b, const value *v);
int  mp_read(const uint8_t *p, int n, value *out);   // -> the bytes read, 0: not one (or cut, or over 32 deep); *out: value_free it

// ---- TCP on this computer only (127.0.0.1), never waiting: the assistants' door (editor/mcp.h) ----
#define TCP_NONE ((intptr_t)-1)
intptr_t tcp_listen(int *port);           // *port: the one it got
intptr_t tcp_accept(intptr_t listening);  // TCP_NONE: nobody
intptr_t tcp_connect(int port);
int      tcp_send(intptr_t s, const void *p, int n);   // sent now (0: full, later); -1: closed
int      tcp_recv(intptr_t s, void *p, int cap);       // 0: nothing yet; -1: closed
void     tcp_close(intptr_t s);

// ---- the pretend network: messages between players of one program, late, lost, twice; the same each run (seed) ----
typedef struct netsim netsim;
typedef struct netsim_quality { double latency, jitter, loss, dup; } netsim_quality;   // one way, s; 0..1
netsim *netsim_new(unsigned seed);
void    netsim_free(netsim *);
void    netsim_set(netsim *, netsim_quality q);
void    netsim_cut(netsim *, int player, bool cut);   // its link: nothing goes through
void    netsim_advance(netsim *, double dt);
long long netsim_bytes(netsim *);         // sent so far

// ---- a session ----
typedef struct net net;
enum { NET_PLAYERS = 4, NET_WATCH = 8, NET_SEATS = NET_PLAYERS + NET_WATCH };   // (seats 5 to 12: who only watches)
enum { NET_JOINING, NET_ON, NET_ENDED };  // (ended: refused, or the host is gone: net_status says)
net *net_sim(world *, code *, netsim *, int player);   // a seat of the pretend network (1: the host), in at once
void net_sim_seat(net *, int player, bool in);   // (its host: a player comes, goes)
int  net_chimes(net *);                   // each frame: a sound as somebody comes in, the same an octave lower as they leave (NULL: no session)
net *net_host(world *, code *, const char *game, int port, char *err, int errcap);   // port 0: the game's own (net_port)
net *net_join(world *, code *, const char *game, const char *address, char *err, int errcap);   // "1.2.3.4", "name:port", "[2001:db8::1]:port"; NULL: whoever hosts it on this network
net *net_watch(world *, code *, const char *game, const char *address, char *err, int errcap);   // the same, to look on: it isn't a player, its keys do nothing
bool net_watching(net *);                 // we only look on
int  net_watchers(net *);                 // (the host) how many do
bool net_seated(net *, int seat);         // somebody there: a player, or one who watches
bool net_id(net *, int seat, char *out, int cap);   // who that is: a name made of its machine's key, which it proved to have ("k7qm-3fda-9x0b"); false: not known (players only know the host's)
void net_free(net *);                     // (says bye)
// through home routers: the host's room at an introducer ("den@1.2.3.4"), joined by that name (net_join's address). "@1.2.3.4": a room by the
// host's own id, which nobody else can have. Each tries the other's IPv6, home and outside addresses, and where a router makes an opening for each
// it sends to, the next ones it'll make; 3 s with no way through: a relay
bool net_via(net *, const char *room, char *err, int errcap);
bool net_open_port(net *);                // (the host) the home router asked to open our port while we host: PCP, NAT-PMP, UPnP; the Log says how it went
int  net_port_open(net *, char *at, int cap);   // 0 not asked, 1 asking, 2 open (at: joined there from outside), -1 no (at: why)
typedef struct netintro netintro;
netintro *net_introducer(int port);       // 0: its own port (net_port("introducer", 0))
void net_introducer_free(netintro *);
void net_introducer_poll(netintro *);
void net_introducer_at(netintro *, char *out, int cap);
// who hosts a game on this network, asked every second
typedef struct nethost { char address[64]; int players, watching; uint64_t seen; } nethost;
typedef struct netlook netlook;
netlook *net_look(const char *game);
void net_look_free(netlook *);
int  net_look_poll(netlook *, const nethost **out);   // -> how many
// a pretend internet with home routers, for the tests: by whom they let in (anybody an opening was made for; who was sent to, any
// port of theirs; that very port; and symmetric: an opening of its own for each)
typedef struct netinet netinet;
enum { NAT_FULL, NAT_RESTRICTED, NAT_PORT, NAT_SYMMETRIC };
netinet *netinet_new(void);
void netinet_free(netinet *);
int  netinet_router(netinet *, int kind);
void netinet_makes(netinet *, int router, int step, bool six);   // (how far apart its openings are, 0: anywhere; it has IPv6)
netintro *net_introducer_inet(netinet *);
net *net_host_inet(world *, code *, const char *game, netinet *, int router);
net *net_join_inet(world *, code *, const char *game, const char *room, netinet *, int router);
int  net_port(const char *game, int i);   // the i-th (0..7) of the ports a game is hosted at, from its name
void net_tick(net *, double dt);          // after each tick of the world: ours sent, theirs put in
void net_pump(net *);                     // a frame with no tick (paused, joining): still there
int  net_state(net *);
int  net_me(net *);                       // our player
bool net_in(net *, int player);           // in the game?
bool net_kick(net *, int player);         // (the host)
bool net_owns(net *, node_h);             // is it ours to decide? (untagged: yes)
double net_now(net *);                    // our clock (in a tick: its end's)
double net_rtt(net *, int player);        // s, 0: not measured
void net_event(net *, const char *name, const char *data);   // (the host) to every player, once and in order
// lag compensation: node path as its player had it when they were being shown our node ours as it was at our time t.
// false: they haven't seen that yet. *out: { kind: value }
bool net_as_seen(net *, const char *path, double t, const char *ours, value *out);
void net_interest(net *, int player, const char *path, bool yes);   // (the host) no: that tagged node isn't sent to that player, who drops it; yes: again, whole
void net_status(net *, char *out, int cap);   // "hosting at 192.168.1.5:21345, 2 players", "player 2, 23 ms"
