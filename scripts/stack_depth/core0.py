# Core 0 (main: USB mode, or device_main: audio and on Pico W the WiFi poll
# loop; plus its interrupt handlers): model and paths for stack_depth.py.
# The lwIP callback rules are deliberately wide, and that graph has cycles:
# these sums are rough upper bounds, a path may nest callbacks that never
# nest on the card. The interrupt rows are to be ADDED to a thread row (+32
# bytes of exception frame each).
import os
exec(open(os.path.join(os.path.dirname(os.path.abspath(MODEL_FILE)), 'core1.py')).read().split('\nBOOT = ')[0])

TCPCB = [r'^altcp_tcp_(connected|recv|sent|poll|err|accept)$', r'^rest_(recv|accept|err|poll)\(', r'^ws_(connected|recv|err)\(', r'^tcp_recv_null$', r'^tcp_accept_null$']
IND += [
    (r'^cyw43_arch_poll$|^cyw43_await_background|^cyw43_delay_|^cyw43_thread_|^cyw43_schedule', [r'^async_context_poll_']),
    (r'^async_context_', [r'^cyw43_do_poll$', r'^lwip_timeout_reached$', r'^cyw43_sleep_timeout_reached$', r'^lwip_timeout_worker$', r'^cyw43_poll_worker$']),
    (r'^cyw43_cb_process_ethernet$', [r'^ethernet_input$']),
    (r'^cyw43_cb_process_async_event$|^cyw43_ll_process_packets$|^scan_finish', [r'^scan_result_cb', r'^scan_finish', r'^cyw43_cb_tcpip_']),
    (r'^(ethernet_output|ip4_output_if|ip4_output_if_src|ip4_frag|etharp_\w+)$', [r'^etharp_output$', r'^cyw43_netif_output$', r'^ethernet_output$']),
    (r'^netif_', [r'^cyw43_netif_init$', r'^etharp_output$', r'^netif_null_output_ip4$']),
    (r'^tcp_', TCPCB),
    (r'^altcp_(?!tcp_)', [r'^altcp_tcp_']),
    (r'^altcp_tcp_', [r'^httpc_tcp_']),
    (r'^httpc_|^http_client_request_async', [r'^cloud_(receive|download)_fn', r'^http_client_header_print_fn', r'^cloud_\w*(result|done)\w*']),
    (r'^udp_input$', [r'^dhcp_recv$', r'^dns_recv$', r'^sntp_recv$', r'^mdns_recv$']),
    (r'^igmp_', [r'^cyw43_netif_update_igmp_mac_filter$']),
    (r'^dns_', [r'^httpc_dns_found$', r'^sntp_dns_found$', r'^ws_dns_found\(']),
    (r'^sys_check_timeouts$|^lwip_cyclic_timer$|^sys_timeout', [r'^tcp_tmr$', r'^etharp_tmr$', r'^dhcp_coarse_tmr$', r'^dhcp_fine_tmr$', r'^dns_tmr$', r'^sntp_request$', r'^sntp_retry$', r'^lwip_cyclic_timer$', r'^ip_reass_tmr$', r'^igmp_tmr$']),
    # mDNS's timers run from the timer check only (the rule above also lets whoever SETS a timer reach the old ones: wide)
    (r'^sys_check_timeouts$', [r'^mdns_probe_and_announce$', r'^mdns_handle_tc_question$', r'^mdns_send_(uni|multi)cast_msg_delayed_ipv4$', r'^mdns_multicast_\w+$']),
    (r'^i2s_audio_poll|^continue_fill_buffer', [r'^(non-virtual thunk to )?(SN76489Device|CTCDevice)::(processWrites|renderSample)']),
    (r'^core0_poll_loop|^rest_parse_and_handle', [r'^UnicardDevice::(cloudDone|cloudSinkAdd)', r'^rest_\w*cmd\w*']),
    (r'^alarm_pool_irq_handler$', [r'^sleep_until_callback$']),
    (r'^core_stack_core0_from_top$', [r'^escape_hatch']),
    (r'^tud_task_ext$|^usbd_', [r'^(mscd|cdcd)_\w+$', r'^usbd_control_xfer_cb$']),
    (r'^dcd_|^hw_handle', [r'^dcd_event_handler$']),
]
LEAF_IND += [r'^__wrap___ctzsi2$', r'^cyw43_arch_(de)?init$', r'^cyw43_driver_(de)?init$', r'^lwip_nosys_(de)?init$', r'^tud_rhport_init$', r'^gpio_']

def P(label, chain, **kw):
    kw.setdefault('ignore', [])
    return (label, chain, kw)
LN = [r'^two_way_long_needle$']
NOUSB = [r'^tud_', r'^stdio_init_all', r'^msc_disk_task', r'^cdc_task'] + LN
T = 'main>device_main>core0_poll_loop'
def only(*names):
    return [(r'^core0_poll_loop', r'^(?!' + '|'.join(names) + r').*')]
# mDNS (mzpico.local): what a packet or a timer of it reaches, without the
# callbacks of other protocols the wide rules would nest under it
UDP = T + '>cyw43_arch_poll>async_context_poll_poll>async_context_base_execute_once>cyw43_do_poll>cyw43_poll_func>cyw43_ll_process_packets>cyw43_cb_process_ethernet>ethernet_input>ip4_input>udp_input'
TMR = T + '>cyw43_arch_poll>async_context_poll_poll>async_context_base_execute_once>lwip_timeout_reached>sys_check_timeouts'
NOSVC = LN + [r'^mdns_add_srv_answer$', r'^mdns_add_service', r'^mdns_add_txt_answer$', r'^mdns_add_any_service', r'^tcp_', r'^altcp', r'^rest_', r'^dhcp_', r'^dns_', r'^sntp_', r'^scan_', r'^ip4_frag$', r'^ws_', r'^httpc', r'^cloud_', r'^igmp_', r'^cyw43_cb_process_async_event$', r'^cyw43_cb_tcpip']
PATHS = [
    P('core0 thread: everything (W: WiFi poll loop)', 'main', ignore=NOUSB),
    P('core0 thread: cyw43_arch_poll (lwIP input, REST, relay)', T + '>cyw43_arch_poll', ignore=LN),
    P('core0 thread: REST request', T + '>cyw43_arch_poll>async_context_poll_poll>async_context_base_execute_once>cyw43_do_poll>cyw43_poll_func>cyw43_ll_process_packets>cyw43_cb_process_ethernet>ethernet_input>ip4_input>tcp_input>rest_recv', ignore=LN),
    P('core0 thread: mDNS, any response on the network', UDP + '>mdns_recv>mdns_handle_response', ignore=NOSVC),
    P('core0 thread: mDNS, a question', UDP + '>mdns_recv>mdns_handle_question', ignore=NOSVC + [r'^mdns_handle_probe_tiebreaking$']),
    P('core0 thread: mDNS, a probe for our name while we probe', UDP + '>mdns_recv>mdns_handle_question>mdns_handle_probe_tiebreaking', ignore=NOSVC),
    P('core0 thread: mDNS timers (probe and announce)', TMR + '>mdns_probe_and_announce', ignore=NOSVC),
    P('core0 thread: received files to storage', T + '>rest_api_poll', ignore=LN),
    P('core0 thread: cloud HTTP (http_request_and_wait)', T + '>http_request_and_wait', ignore=LN),
    P('core0 thread: net relay poll', T + '>net_relay_poll', ignore=LN),
    P('core0 thread: audio poll', T + '>i2s_audio_poll'),
    P('core0 thread: wifi join/init', T, cut=only('cyw43_arch_init', r'cyw43_arch_wifi_connect\w*', r'cyw43_wifi_\w+', r'cyw43_arch_\w+'), ignore=LN),
    P('core0 irq: reset (sets the soft reset flag; the escape hatch leaves from here)', 'reset_handler', ignore=LN + [r'^escape_hatch']),
    P('core0: reset escape hatch, from the TOP of the stack (flushAll; on top of nothing)', 'escape_hatch', ignore=LN),
    P('core0 irq: dma (audio)', 'dma_irq_handler'),
    P('core0 irq: alarm pool', 'alarm_pool_irq_handler'),
    P('core0 irq: multicore lockout', 'multicore_lockout_handler'),
    P('core0 irq: cyw43 gpio', 'cyw43_gpio_irq_handler'),
    P('usb mode thread: tud_task (MSC, mount)', 'main>tud_task_ext'),
    P('usb mode thread: msc_disk_task', 'main>msc_disk_task'),
    P('usb mode irq', 'dcd_rp2040_irq'),
]
# The wide rows are without mDNS and without the radio's multicast filter:
# the wide rules let a TCP callback's send reach that filter's ioctl, and
# under an ioctl a second input with mDNS's large frames - a nesting the card
# does not have (a send that waits for the radio does not hand frames on,
# cyw43_ll.c says why; the filter is set from the main loop and at shutdown).
# mDNS has its own rows.
PATHS = [(l, c, k if 'mDNS' in l or not l.startswith('core0') else {**k, 'ignore': k.get('ignore', []) + [r'^mdns_recv$', r'^cyw43_ll_wifi_update_multicast_filter$', r'^mdns_']}) for (l, c, k) in PATHS]
if os.environ.get('STACK_NOERR'):
    PATHS = [(l, c, {**k, 'ignore': k.get('ignore', []) + [r'^error_message_printf$']}) for (l, c, k) in PATHS]
