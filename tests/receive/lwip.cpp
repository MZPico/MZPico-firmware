// lwIP's raw TCP on real sockets, as strict as the card's where it matters:
// at most 5 connections, a window of 4 segments that only tcp_recved() opens
// again, segments cut and chained at random, a reset for a connection closed
// with unread data
#include "lwip/tcp.h"
#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>
uint32_t rx_ms(void);
int lwip_pbufs, lwip_pcbs, lwip_errors, lwip_port;
constexpr int MSS = 1460, WND = 4 * MSS, SND = 8 * MSS;
struct tcp_pcb {
    int fd = -1; bool listen = false, dead = false, fin = false, closed = false;
    void* arg = nullptr; tcp_recv_fn recv = nullptr; tcp_err_fn err = nullptr; tcp_poll_fn poll = nullptr; tcp_sent_fn sent = nullptr; tcp_accept_fn accept = nullptr;
    u8_t every = 0; uint32_t polled = 0; int unacked = 0; std::string out;
};
static std::vector<tcp_pcb*> all;
#define BAD(...) do { lwip_errors++; printf("LWIP: " __VA_ARGS__); printf("\n"); } while (0)
static bool live(tcp_pcb* p) { for (auto* q : all) if (q == p && !p->dead && !p->closed) return true; BAD("a connection that is gone is used"); return false; }
tcp_pcb* tcp_new_ip_type(int) { auto* p = new tcp_pcb; p->fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0); all.push_back(p); return p; }
err_t tcp_bind(tcp_pcb* p, const void*, u16_t) {
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); socklen_t n = sizeof(a);
    if (bind(p->fd, (sockaddr*)&a, n) || getsockname(p->fd, (sockaddr*)&a, &n)) return ERR_VAL;
    lwip_port = ntohs(a.sin_port); return ERR_OK;
}
tcp_pcb* tcp_listen_with_backlog(tcp_pcb* p, u8_t) { int rb = 4096; setsockopt(p->fd, SOL_SOCKET, SO_RCVBUF, &rb, sizeof(rb)); listen(p->fd, 8); p->listen = true; return p; }
void tcp_accept(tcp_pcb* p, tcp_accept_fn f) { p->accept = f; }
void tcp_arg(tcp_pcb* p, void* a) { if (live(p)) p->arg = a; }
void tcp_recv(tcp_pcb* p, tcp_recv_fn f) { if (live(p)) p->recv = f; }
void tcp_err(tcp_pcb* p, tcp_err_fn f) { if (live(p)) p->err = f; }
void tcp_sent(tcp_pcb* p, tcp_sent_fn f) { if (live(p)) p->sent = f; }
void tcp_poll(tcp_pcb* p, tcp_poll_fn f, u8_t e) { if (live(p)) { p->poll = f; p->every = e; p->polled = rx_ms(); } }
err_t tcp_close(tcp_pcb* p) {
    if (!live(p)) return ERR_ARG;
    if (p->unacked) { linger l{1, 0}; setsockopt(p->fd, SOL_SOCKET, SO_LINGER, &l, sizeof(l)); p->out.clear(); }   // as lwIP: RST
    p->closed = true; return ERR_OK;
}
void tcp_abort(tcp_pcb* p) { if (live(p)) { p->out.clear(); p->closed = true; } }
err_t tcp_write(tcp_pcb* p, const void* d, u16_t n, u8_t) { if (!live(p)) return ERR_ARG; if (p->out.size() + n > SND) { BAD("send buffer"); return ERR_MEM; } p->out.append((const char*)d, n); return ERR_OK; }
err_t tcp_output(tcp_pcb*) { return ERR_OK; }
u16_t tcp_sndbuf(tcp_pcb* p) { return live(p) && p->out.size() < SND ? (u16_t)(SND - p->out.size()) : 0; }
void tcp_recved(tcp_pcb* p, u16_t n) { if (live(p)) { p->unacked -= n; if (p->unacked < 0) BAD("%d bytes too many acknowledged", -p->unacked); } }
static pbuf* make(const char* d, u16_t n) { auto* b = new pbuf{nullptr, malloc(n), n, n, 1}; memcpy(b->payload, d, n); lwip_pbufs++; return b; }
u8_t pbuf_free(pbuf* b) { u8_t n = 0; while (b && --b->ref == 0) { pbuf* x = b->next; free(b->payload); delete b; lwip_pbufs--; n++; b = x; } return n; }
void pbuf_ref(pbuf* b) { b->ref++; }
void pbuf_cat(pbuf* h, pbuf* t) { for (;; h = h->next) { h->tot_len += t->tot_len; if (!h->next) { h->next = t; return; } } }
u16_t pbuf_copy_partial(const pbuf* b, void* d, u16_t n, u16_t off) {
    u16_t done = 0;
    for (; b && done < n; b = b->next) { if (off >= b->len) { off -= b->len; continue; } u16_t k = b->len - off; if (k > n - done) k = n - done; memcpy((char*)d + done, (char*)b->payload + off, k); done += k; off = 0; }
    return done;
}
bool lwip_left(void) { for (auto* p : all) if (p->closed || p->dead) return true; return false; }
void lwip_poll(void) {
    lwip_pcbs = 0;
    const std::vector<tcp_pcb*> now = all;
    for (tcp_pcb* p : now) {
        if (p->listen && p->closed) { p->dead = true; continue; }
        if (p->listen) {
            if (now.size() > 5) continue;                    // MEMP_NUM_TCP_PCB
            int fd = accept4(p->fd, nullptr, nullptr, SOCK_NONBLOCK);
            if (fd < 0) continue;
            auto* c = new tcp_pcb; c->fd = fd; all.push_back(c);
            if (p->accept(nullptr, c, ERR_OK) != ERR_OK) c->closed = true;
            continue;
        }
        lwip_pcbs++;
        if (!p->out.empty()) { ssize_t n = send(p->fd, p->out.data(), p->out.size() > 3000 ? 1 + rand() % 3000 : p->out.size(), MSG_NOSIGNAL); if (n > 0) { p->out.erase(0, n); if (p->sent && !p->closed) p->sent(p->arg, p, (u16_t)n); } else if (n < 0 && errno != EAGAIN) p->out.clear(); }
        if (p->closed) { if (p->out.empty()) p->dead = true; continue; }
        char b[MSS]; int room = WND - p->unacked; if (room > MSS) room = MSS;
        if (room > 0 && !p->fin && p->recv) {
            ssize_t n = ::recv(p->fd, b, rand() % 4 ? room : 1 + rand() % room, 0);
            if (n > 0) {
                p->unacked += (int)n;
                int cut = rand() % 3 || n < 2 ? 0 : 1 + rand() % ((int)n - 1);
                pbuf* q = make(b, cut ? cut : n);
                if (cut) pbuf_cat(q, make(b + cut, n - cut));
                p->recv(p->arg, p, q, ERR_OK);
            } else if (n == 0) { p->fin = true; p->recv(p->arg, p, nullptr, ERR_OK); }
            else if (errno != EAGAIN) { p->dead = true; if (p->err) p->err(p->arg, ERR_RST); }
        }
        if (!p->closed && !p->dead && p->poll && rx_ms() - p->polled >= p->every * 500u) { p->polled = rx_ms(); p->poll(p->arg, p); }
    }
    for (size_t i = 0; i < all.size(); ) if (all[i]->dead) { ::close(all[i]->fd); delete all[i]; all.erase(all.begin() + i); } else i++;
}
