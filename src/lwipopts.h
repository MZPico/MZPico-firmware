#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                      1
#define LWIP_SOCKET                 0
#define MEM_LIBC_MALLOC             1
#define MEM_ALIGNMENT               4
#define MEM_SIZE                    4000
#define MEMP_NUM_TCP_SEG            32
#define MEMP_NUM_ARP_QUEUE          10
// Receive pbufs (~1.5 KB each, static .bss): 8 hold a full 4-segment
// TCP window twice over. Was 24 (36 KB), which with a mode=cow RAM disk
// left no heap block for a cloud download (unicard CLOUD_FILE_MAX)
#define PBUF_POOL_SIZE              8
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    1
#define TCP_WND                     (4 * TCP_MSS)
#define TCP_MSS                     1460
#define TCP_SND_BUF                 (8 * TCP_MSS)
#define TCP_SND_QUEUELEN            ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))
#define LWIP_NETIF_STATUS_CALLBACK  1
#define LWIP_NETIF_LINK_CALLBACK    1
#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETCONN                0
#define MEM_STATS                   0
#define SYS_STATS                   0
#define MEMP_STATS                  0
#define LINK_STATS                  0
// #define ETH_PAD_SIZE                2
#define LWIP_CHKSUM_ALGORITHM       3
#define LWIP_DHCP                   1
#define LWIP_IPV4                   1
#define LWIP_TCP                    1
#define LWIP_UDP                    1
#define LWIP_DNS                    1
#define LWIP_TCP_KEEPALIVE          1
#define LWIP_NETIF_TX_SINGLE_PBUF   1
#define DHCP_DOES_ARP_CHECK         0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define LWIP_ALTCP 1
#define LWIP_ALTCP_TLS           0
#define LWIP_ALTCP_TLS_MBEDTLS   0

// SNTP (apps/sntp, the card's clock: src/clock.cpp). Asked at once when WiFi
// comes up (clock_ntp_on_connected), then every 6 hours. The answer only
// goes into a core 0 -> core 1 handoff; core 1 sets the RTC.
#define SNTP_SERVER_DNS             1
#define SNTP_STARTUP_DELAY          0
#define SNTP_UPDATE_DELAY           (6UL * 60 * 60 * 1000)
#include <stdint.h>
#ifdef __cplusplus
extern "C"
#endif
void clock_ntp_result(uint32_t sec, uint32_t us);
#define SNTP_SET_SYSTEM_TIME_US(sec, us) clock_ntp_result((sec), (us))
// mzpico.local (apps/mdns, cloud_fs.cpp name_on): the responder only, one
// name and no service. It needs IGMP (the WiFi chip gets the multicast
// address as a filter), one UDP control block more than the default four
// (DHCP, DNS and SNTP have theirs) and one entry of client data on the netif.
// Timers: one for probing and announcing, five per interface for held-back
// answers.
#define LWIP_IGMP                   1
#define LWIP_MDNS_RESPONDER         1
#define LWIP_MDNS_SEARCH            0
#define MDNS_MAX_SERVICES           1
// No stored packets: a question that comes in parts (a host with a long
// list of known answers) would wait 0.5 s in a pool, on a timer of lwIP's
// own that cannot be taken off when the responder is removed - it would
// run on an interface without one. With no pool lwIP drops such a question
// (mdns_recv: "don't reply truncated question if alloc error"); the asker
// asks again.
#define MDNS_MAX_STORED_PKTS        0
#define LWIP_NUM_NETIF_CLIENT_DATA  1
#define MEMP_NUM_UDP_PCB            5
// lwIP's timers: its own, one for SNTP, six for mDNS at the most (none of
// these two is counted by LWIP_NUM_SYS_TIMEOUT_INTERNAL) and four to spare:
// an empty pool is an assert, and that is a panic on core 0
#define MEMP_NUM_SYS_TIMEOUT        (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 1 + 8 + 2)

#endif // LWIPOPTS_H
