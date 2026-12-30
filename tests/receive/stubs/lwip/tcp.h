#pragma once
// The part of lwIP's raw TCP interface src/rest_api.cpp uses, over real
// sockets: lwip.cpp. lwip_poll() stands for cyw43_arch_poll()
#include <stdint.h>
#include <stddef.h>
typedef int8_t err_t; typedef uint8_t u8_t; typedef uint16_t u16_t;
enum { ERR_OK = 0, ERR_MEM = -1, ERR_BUF = -2, ERR_VAL = -6, ERR_ARG = -16, ERR_RST = -14, ERR_ABRT = -13 };
#define TCP_WRITE_FLAG_COPY 1
#define TCP_SND_BUF (8 * 1460)
#define IPADDR_TYPE_ANY 46
#define IP_ANY_TYPE nullptr
struct pbuf { pbuf* next; void* payload; u16_t tot_len, len; int ref; };
struct tcp_pcb;
typedef err_t (*tcp_recv_fn)(void*, tcp_pcb*, pbuf*, err_t);
typedef void (*tcp_err_fn)(void*, err_t);
typedef err_t (*tcp_sent_fn)(void*, tcp_pcb*, u16_t);
typedef err_t (*tcp_poll_fn)(void*, tcp_pcb*);
typedef err_t (*tcp_accept_fn)(void*, tcp_pcb*, err_t);
tcp_pcb* tcp_new_ip_type(int); err_t tcp_bind(tcp_pcb*, const void*, u16_t); tcp_pcb* tcp_listen_with_backlog(tcp_pcb*, u8_t);
void tcp_accept(tcp_pcb*, tcp_accept_fn); void tcp_arg(tcp_pcb*, void*); void tcp_recv(tcp_pcb*, tcp_recv_fn); void tcp_err(tcp_pcb*, tcp_err_fn);
void tcp_sent(tcp_pcb*, tcp_sent_fn); void tcp_poll(tcp_pcb*, tcp_poll_fn, u8_t); err_t tcp_close(tcp_pcb*); void tcp_abort(tcp_pcb*);
u16_t tcp_sndbuf(tcp_pcb*);
err_t tcp_write(tcp_pcb*, const void*, u16_t, u8_t); err_t tcp_output(tcp_pcb*); void tcp_recved(tcp_pcb*, u16_t);
u8_t pbuf_free(pbuf*); void pbuf_ref(pbuf*); void pbuf_cat(pbuf*, pbuf*); u16_t pbuf_copy_partial(const pbuf*, void*, u16_t, u16_t);
void lwip_poll(void);
bool lwip_left(void);        // something is closed, but not gone yet
extern int lwip_pbufs, lwip_pcbs, lwip_errors, lwip_port;
