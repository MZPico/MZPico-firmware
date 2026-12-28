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
    (r'^udp_input$', [r'^dhcp_recv$', r'^dns_recv$', r'^sntp_recv$']),
    (r'^dns_', [r'^httpc_dns_found$', r'^sntp_dns_found$', r'^ws_dns_found\(']),
    (r'^sys_check_timeouts$|^lwip_cyclic_timer$|^sys_timeout', [r'^tcp_tmr$', r'^etharp_tmr$', r'^dhcp_coarse_tmr$', r'^dhcp_fine_tmr$', r'^dns_tmr$', r'^sntp_request$', r'^sntp_retry$', r'^lwip_cyclic_timer$', r'^ip_reass_tmr$']),
    (r'^i2s_audio_poll|^continue_fill_buffer', [r'^(non-virtual thunk to )?(SN76489Device|CTCDevice)::(processWrites|renderSample)']),
    (r'^core0_poll_loop|^rest_parse_and_handle', [r'^UnicardDevice::(cloudDone|cloudSinkAdd)', r'^rest_\w*cmd\w*']),
    (r'^alarm_pool_irq_handler$', [r'^sleep_until_callback$']),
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
PATHS = [
    P('core0 thread: everything (W: WiFi poll loop)', 'main', ignore=NOUSB),
    P('core0 thread: cyw43_arch_poll (lwIP input, REST, relay)', T + '>cyw43_arch_poll', ignore=LN),
    P('core0 thread: REST request', T + '>cyw43_arch_poll>async_context_poll_poll>async_context_base_execute_once>cyw43_do_poll>cyw43_poll_func>cyw43_ll_process_packets>cyw43_cb_process_ethernet>ethernet_input>ip4_input>tcp_input>rest_recv', ignore=LN),
    P('core0 thread: received files to storage', T + '>rest_api_poll', ignore=LN),
    P('core0 thread: cloud HTTP (http_request_and_wait)', T + '>http_request_and_wait', ignore=LN),
    P('core0 thread: net relay poll', T + '>net_relay_poll', ignore=LN),
    P('core0 thread: audio poll', T + '>i2s_audio_poll'),
    P('core0 thread: wifi join/init', T, cut=only('cyw43_arch_init', r'cyw43_arch_wifi_connect\w*', r'cyw43_wifi_\w+', r'cyw43_arch_\w+'), ignore=LN),
    P('core0 irq: reset escape hatch (flushAll)', 'reset_handler', ignore=LN),
    P('core0 irq: dma (audio)', 'dma_irq_handler'),
    P('core0 irq: alarm pool', 'alarm_pool_irq_handler'),
    P('core0 irq: multicore lockout', 'multicore_lockout_handler'),
    P('core0 irq: cyw43 gpio', 'cyw43_gpio_irq_handler'),
    P('usb mode thread: tud_task (MSC, mount)', 'main>tud_task_ext'),
    P('usb mode thread: msc_disk_task', 'main>msc_disk_task'),
    P('usb mode irq', 'dcd_rp2040_irq'),
]
if os.environ.get('STACK_NOERR'):
    PATHS = [(l, c, {**k, 'ignore': k.get('ignore', []) + [r'^error_message_printf$']}) for (l, c, k) in PATHS]
