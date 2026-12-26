#ifndef BRIGHTOS_NET_H
#define BRIGHTOS_NET_H

int net_init(void);
int net_self_test(void);
unsigned int net_controller_count(void);
unsigned int net_rtl8139_count(void);
unsigned int net_e1000_count(void);
const char *net_ipv4_address(void);
const char *net_subnet_mask(void);
const char *net_gateway_address(void);
const char *net_dns_address(void);
const char *net_hardware_status(void);
const char *net_stack_status(void);
int net_send_frame(const unsigned char *frame, unsigned int length);
int net_dns_resolve(const char *hostname, unsigned char result[4]);
void net_poll(void);
unsigned int net_received_frames(void);
unsigned int net_arp_replies(void);
unsigned int net_icmp_echo_replies(void);

#endif
