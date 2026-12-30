/*
 * BrightOS Ethernet and basic DHCP client.
 * Supports RTL8139 and Intel 82540EM polling drivers.
 */
#include "net.h"
#include "pci.h"
#include "serial.h"
#include "rtl8139.h"
#include "e1000.h"
#include "interrupts.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

static u32 controller_count;
static u32 rtl8139_count;
static u32 e1000_count;
static u32 received_frames;
static u32 rejected_frames;
static int initialized;
static int protocol_test_passed;
static int rtl8139_active;
static int e1000_active;
static int active_driver;
static u8 receive_buffer[1600];
static u8 ipv4_address[4];
static u8 subnet_mask[4];
static u8 gateway_address[4];
static u8 dns_address[4];
static u8 gateway_mac[6];
static int gateway_mac_valid;
static int dns_pending;
static int dns_complete;
static int dns_found;
static u16 dns_transaction_id;
static u8 dns_result[4];
static u8 offered_address[4];
static u8 dhcp_server[4];
static u32 dhcp_state;
static char ipv4_text[16];

#define DHCP_XID 0x42524947u
#define DHCP_COOKIE 0x63825363u

static u16 read_be16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
}

static u32 read_be32(const u8 *p)
{
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) |
           ((u32)p[2] << 8) | p[3];
}

static void write_be16(u8 *p, u16 value)
{
    p[0] = (u8)(value >> 8);
    p[1] = (u8)value;
}

static void write_be32(u8 *p, u32 value)
{
    p[0] = (u8)(value >> 24);
    p[1] = (u8)(value >> 16);
    p[2] = (u8)(value >> 8);
    p[3] = (u8)value;
}

static u16 checksum(const u8 *data, u32 length)
{
    u32 sum = 0u;
    u32 i = 0u;
    while (i + 1u < length) {
        sum += read_be16(data + i);
        i += 2u;
    }
    if (i < length) sum += (u32)data[i] << 8;
    while ((sum >> 16) != 0u) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (u16)~sum;
}

static int ethernet_validate(const u8 *frame, u32 length)
{
    u16 type;
    if (frame == (const u8 *)0 || length < 14u || length > 1518u) return 0;
    type = read_be16(frame + 12u);
    if (type == 0x0806u) {
        const u8 *arp = frame + 14u;
        if (length < 42u || read_be16(arp) != 1u ||
            read_be16(arp + 2u) != 0x0800u ||
            arp[4] != 6u || arp[5] != 4u ||
            (read_be16(arp + 6u) != 1u &&
             read_be16(arp + 6u) != 2u)) return 0;
        return 1;
    }
    if (type == 0x0800u) {
        const u8 *ip = frame + 14u;
        u32 header_length;
        u32 total_length;
        if (length < 34u || (ip[0] >> 4) != 4u) return 0;
        header_length = (u32)(ip[0] & 0x0Fu) * 4u;
        total_length = read_be16(ip + 2u);
        if (header_length < 20u || header_length > 60u ||
            total_length < header_length ||
            total_length > length - 14u ||
            checksum(ip, header_length) != 0u) return 0;
        return 1;
    }
    return 0;
}

static const u8 *active_mac(void)
{
    if (active_driver == 1) return rtl8139_mac_address();
    if (active_driver == 2) return e1000_mac_address();
    return (const u8 *)0;
}

static int dhcp_send(u8 message_type)
{
    u8 frame[14u + 20u + 8u + 300u];
    u8 *ip = frame + 14u;
    u8 *udp = ip + 20u;
    u8 *bootp = udp + 8u;
    u8 *options = bootp + 240u;
    const u8 *mac = active_mac();
    u32 option_length = 0u;
    u32 dhcp_length;
    u32 ip_length;
    u32 i;
    u16 ip_sum;

    if (mac == (const u8 *)0 || active_driver == 0) return 0;
    for (i = 0u; i < sizeof(frame); ++i) frame[i] = 0u;
    for (i = 0u; i < 6u; ++i) {
        frame[i] = 0xFFu;
        frame[6u + i] = mac[i];
    }
    write_be16(frame + 12u, 0x0800u);

    bootp[0] = 1u;
    bootp[1] = 1u;
    bootp[2] = 6u;
    write_be32(bootp + 4u, DHCP_XID);
    bootp[10] = 0x80u;
    for (i = 0u; i < 6u; ++i) bootp[28u + i] = mac[i];
    write_be32(bootp + 236u, DHCP_COOKIE);

    options[option_length++] = 53u;
    options[option_length++] = 1u;
    options[option_length++] = message_type;
    if (message_type == 3u) {
        options[option_length++] = 50u;
        options[option_length++] = 4u;
        for (i = 0u; i < 4u; ++i) {
            options[option_length++] = offered_address[i];
        }
        options[option_length++] = 54u;
        options[option_length++] = 4u;
        for (i = 0u; i < 4u; ++i) {
            options[option_length++] = dhcp_server[i];
        }
    }
    options[option_length++] = 55u;
    options[option_length++] = 4u;
    options[option_length++] = 1u;
    options[option_length++] = 3u;
    options[option_length++] = 6u;
    options[option_length++] = 51u;
    options[option_length++] = 255u;
    dhcp_length = 240u + option_length;
    while (dhcp_length < 300u) {
        options[option_length++] = 0u;
        ++dhcp_length;
    }

    for (i = 0u; i < 20u; ++i) ip[i] = 0u;
    ip[0] = 0x45u;
    write_be16(ip + 2u, (u16)(20u + 8u + dhcp_length));
    write_be16(ip + 4u, (u16)DHCP_XID);
    write_be16(ip + 6u, 0x4000u);
    ip[8] = 64u;
    ip[9] = 17u;
    ip[16] = 255u; ip[17] = 255u; ip[18] = 255u; ip[19] = 255u;
    ip_sum = checksum(ip, 20u);
    write_be16(ip + 10u, ip_sum);

    write_be16(udp, 68u);
    write_be16(udp + 2u, 67u);
    write_be16(udp + 4u, (u16)(8u + dhcp_length));
    write_be16(udp + 6u, 0u);
    ip_length = 14u + 20u + 8u + dhcp_length;
    return net_send_frame(frame, ip_length);
}

static void copy_ipv4(u8 *destination, const u8 *source)
{
    u32 i;
    for (i = 0u; i < 4u; ++i) destination[i] = source[i];
}

static void dhcp_process(const u8 *frame, u32 length)
{
    const u8 *ip;
    const u8 *udp;
    const u8 *bootp;
    const u8 *options;
    u32 ip_header;
    u32 ip_total;
    u32 udp_length;
    u32 dhcp_length;
    u32 offset;
    u32 message_type = 0u;
    u8 server[4] = {0u, 0u, 0u, 0u};
    u8 mask[4] = {0u, 0u, 0u, 0u};
    u8 router[4] = {0u, 0u, 0u, 0u};
    u8 dns[4] = {0u, 0u, 0u, 0u};
    int has_server = 0;

    if (length < 14u + 20u + 8u + 240u ||
        read_be16(frame + 12u) != 0x0800u) return;
    ip = frame + 14u;
    ip_header = (u32)(ip[0] & 0x0Fu) * 4u;
    ip_total = read_be16(ip + 2u);
    if ((ip[0] >> 4) != 4u || ip_header < 20u ||
        ip_header > 60u || ip[9] != 17u ||
        ip_total < ip_header + 8u + 240u ||
        ip_total > length - 14u) return;
    udp = ip + ip_header;
    udp_length = read_be16(udp + 4u);
    if (read_be16(udp) != 67u || read_be16(udp + 2u) != 68u ||
        udp_length < 8u + 240u || udp_length > ip_total - ip_header) return;
    bootp = udp + 8u;
    dhcp_length = udp_length - 8u;
    if (bootp[0] != 2u || bootp[1] != 1u || bootp[2] != 6u ||
        read_be32(bootp + 4u) != DHCP_XID ||
        read_be32(bootp + 236u) != DHCP_COOKIE) return;

    copy_ipv4(offered_address, bootp + 16u);
    options = bootp + 240u;
    offset = 0u;
    while (offset < dhcp_length - 240u) {
        u8 code = options[offset++];
        u8 option_length;
        if (code == 0u) continue;
        if (code == 255u) break;
        if (offset >= dhcp_length - 240u) return;
        option_length = options[offset++];
        if ((u32)option_length > dhcp_length - 240u - offset) return;
        if (code == 53u && option_length == 1u) {
            message_type = options[offset];
        } else if (code == 54u && option_length == 4u) {
            copy_ipv4(server, options + offset);
            has_server = 1;
        } else if (code == 1u && option_length == 4u) {
            copy_ipv4(mask, options + offset);
        } else if (code == 3u && option_length >= 4u) {
            copy_ipv4(router, options + offset);
        } else if (code == 6u && option_length >= 4u) {
            copy_ipv4(dns, options + offset);
        }
        offset += option_length;
    }

    if (message_type == 2u && dhcp_state == 1u) {
        copy_ipv4(dhcp_server, has_server ? server : ip + 12u);
        serial_write("BRIGHTOS_DHCP_OFFER\n");
        dhcp_state = 2u;
        if (!dhcp_send(3u)) serial_write("BRIGHTOS_DHCP_REQUEST_SEND_FAILED\n");
    } else if (message_type == 5u && dhcp_state == 2u) {
        copy_ipv4(ipv4_address, offered_address);
        copy_ipv4(subnet_mask, mask);
        copy_ipv4(gateway_address, router);
        copy_ipv4(dns_address, dns);
        dhcp_state = 3u;
        serial_write("BRIGHTOS_DHCP_CONFIGURED\n");
    } else if (message_type == 6u) {
        dhcp_state = 0u;
        serial_write("BRIGHTOS_DHCP_NAK\n");
    }
}


static u32 arp_replies;
static u32 icmp_echo_replies;


static u32 arp_build_reply(const u8 *frame, u32 length, u8 *reply,
                           u32 capacity, const u8 *local_mac,
                           const u8 *local_ip)
{
    const u8 *arp;
    u32 i;
    if (frame == (const u8 *)0 || reply == (u8 *)0 ||
        local_mac == (const u8 *)0 || local_ip == (const u8 *)0 ||
        capacity < 42u || length < 42u ||
        read_be16(frame + 12u) != 0x0806u) return 0u;
    arp = frame + 14u;
    if (read_be16(arp) != 1u || read_be16(arp + 2u) != 0x0800u ||
        arp[4] != 6u || arp[5] != 4u || read_be16(arp + 6u) != 1u ||
        arp[24] != local_ip[0] || arp[25] != local_ip[1] ||
        arp[26] != local_ip[2] || arp[27] != local_ip[3]) return 0u;

    for (i = 0u; i < 6u; ++i) {
        reply[i] = arp[8u + i];
        reply[6u + i] = local_mac[i];
        reply[32u + i] = arp[8u + i];
    }
    write_be16(reply + 12u, 0x0806u);
    write_be16(reply + 14u, 1u);
    write_be16(reply + 16u, 0x0800u);
    reply[18] = 6u;
    reply[19] = 4u;
    write_be16(reply + 20u, 2u);
    for (i = 0u; i < 6u; ++i) reply[22u + i] = local_mac[i];
    for (i = 0u; i < 4u; ++i) {
        reply[28u + i] = local_ip[i];
        reply[38u + i] = arp[14u + i];
    }
    return 42u;
}

static u32 icmp_build_echo_reply(const u8 *frame, u32 length, u8 *reply,
                                 u32 capacity, const u8 *local_ip)
{
    const u8 *ip;
    u8 *out_ip;
    u8 *icmp;
    u32 header_length;
    u32 total_length;
    u32 i;
    u16 value;

    if (frame == (const u8 *)0 || reply == (u8 *)0 ||
        local_ip == (const u8 *)0 || length < 42u ||
        read_be16(frame + 12u) != 0x0800u) return 0u;
    ip = frame + 14u;
    header_length = (u32)(ip[0] & 0x0Fu) * 4u;
    total_length = read_be16(ip + 2u);
    if ((ip[0] >> 4) != 4u || header_length < 20u ||
        header_length > 60u || total_length < header_length + 8u ||
        total_length > length - 14u || total_length + 14u > capacity ||
        ip[9] != 1u || (read_be16(ip + 6u) & 0x3FFFu) != 0u ||
        ip[16] != local_ip[0] || ip[17] != local_ip[1] ||
        ip[18] != local_ip[2] || ip[19] != local_ip[3]) return 0u;

    icmp = (u8 *)(ip + header_length);
    if (icmp[0] != 8u || icmp[1] != 0u ||
        checksum(icmp, total_length - header_length) != 0u) return 0u;

    for (i = 0u; i < 6u; ++i) {
        reply[i] = frame[6u + i];
        reply[6u + i] = frame[i];
    }
    write_be16(reply + 12u, 0x0800u);
    for (i = 0u; i < total_length; ++i) reply[14u + i] = ip[i];

    out_ip = reply + 14u;
    for (i = 0u; i < 4u; ++i) {
        u8 source = out_ip[12u + i];
        out_ip[12u + i] = out_ip[16u + i];
        out_ip[16u + i] = source;
    }
    out_ip[8] = 64u;
    out_ip[10] = 0u;
    out_ip[11] = 0u;
    value = checksum(out_ip, header_length);
    write_be16(out_ip + 10u, value);

    icmp = out_ip + header_length;
    icmp[0] = 0u;
    icmp[2] = 0u;
    icmp[3] = 0u;
    value = checksum(icmp, total_length - header_length);
    write_be16(icmp + 2u, value);
    return 14u + total_length;
}

static int ipv4_equal(const u8 *left, const u8 *right)
{
    return left[0] == right[0] && left[1] == right[1] &&
           left[2] == right[2] && left[3] == right[3];
}

static int arp_send_request(const u8 target_ip[4])
{
    u8 frame[42];
    const u8 *mac = active_mac();
    u32 i;
    if (mac == (const u8 *)0 || target_ip == (const u8 *)0) return 0;
    for (i = 0u; i < 6u; ++i) {
        frame[i] = 0xFFu;
        frame[6u + i] = mac[i];
        frame[22u + i] = mac[i];
        frame[32u + i] = 0u;
    }
    write_be16(frame + 12u, 0x0806u);
    write_be16(frame + 14u, 1u);
    write_be16(frame + 16u, 0x0800u);
    frame[18] = 6u;
    frame[19] = 4u;
    write_be16(frame + 20u, 1u);
    for (i = 0u; i < 4u; ++i) {
        frame[28u + i] = ipv4_address[i];
        frame[38u + i] = target_ip[i];
    }
    return net_send_frame(frame, sizeof(frame));
}

static void arp_process(const u8 *frame, u32 length)
{
    u8 reply[42];
    const u8 *mac = active_mac();
    const u8 *arp;
    u32 reply_length;
    u32 i;
    if (dhcp_state != 3u || mac == (const u8 *)0 ||
        length < 42u || read_be16(frame + 12u) != 0x0806u) return;
    arp = frame + 14u;

    /* Learn the default gateway MAC from its ARP reply to our request. */
    if (read_be16(arp + 6u) == 2u &&
        ipv4_equal(arp + 14u, gateway_address) &&
        ipv4_equal(arp + 24u, ipv4_address)) {
        int target_is_us = 1;
        for (i = 0u; i < 6u; ++i) {
            if (arp[18u + i] != mac[i]) target_is_us = 0;
        }
        if (target_is_us) {
            for (i = 0u; i < 6u; ++i) gateway_mac[i] = arp[8u + i];
            gateway_mac_valid = 1;
        }
        return;
    }

    reply_length = arp_build_reply(frame, length, reply, sizeof(reply),
                                   mac, ipv4_address);
    if (reply_length != 0u && net_send_frame(reply, reply_length))
        ++arp_replies;
}

static void icmp_process(const u8 *frame, u32 length)
{
    u8 reply[1518];
    u32 reply_length;
    if (dhcp_state != 3u) return;
    reply_length = icmp_build_echo_reply(frame, length, reply,
                                         sizeof(reply), ipv4_address);
    if (reply_length != 0u && net_send_frame(reply, reply_length)) {
        ++icmp_echo_replies;
    }
}

static int dns_encode_name(const char *hostname, u8 *output,
                            u32 capacity, u32 *encoded_length);

int net_self_test(void)
{
    u8 arp[42] = {0};
    u8 arp_reply[42] = {0};
    u8 ip[42] = {0};
    u8 ip_reply[1518] = {0};
    const u8 local_mac[6] = {0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0x01u};
    const u8 peer_mac[6] = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
    const u8 local_ip[4] = {192u, 0u, 2u, 10u};
    const u8 peer_ip[4] = {192u, 0u, 2u, 20u};
    u32 i;
    u16 sum;
    u32 reply_length;

    /* Validate and build a complete Ethernet ARP request/reply pair. */
    for (i = 0u; i < 6u; ++i) {
        arp[i] = 0xFFu;
        arp[6u + i] = peer_mac[i];
    }
    write_be16(arp + 12u, 0x0806u);
    write_be16(arp + 14u, 1u);
    write_be16(arp + 16u, 0x0800u);
    arp[18] = 6u;
    arp[19] = 4u;
    write_be16(arp + 20u, 1u);
    for (i = 0u; i < 6u; ++i) arp[22u + i] = peer_mac[i];
    for (i = 0u; i < 4u; ++i) {
        arp[28u + i] = peer_ip[i];
        arp[38u + i] = local_ip[i];
    }
    if (!ethernet_validate(arp, sizeof(arp))) return 0;
    reply_length = arp_build_reply(arp, sizeof(arp), arp_reply,
                                   sizeof(arp_reply), local_mac, local_ip);
    if (reply_length != 42u || read_be16(arp_reply + 20u) != 2u ||
        arp_reply[0] != peer_mac[0] || arp_reply[6] != local_mac[0] ||
        arp_reply[22] != local_mac[0] || arp_reply[32] != peer_mac[0] ||
        arp_reply[28] != local_ip[0] || arp_reply[38] != peer_ip[0]) {
        return 0;
    }
    arp[18] = 5u;
    if (ethernet_validate(arp, sizeof(arp))) return 0;

    /* Validate an ICMP echo request and verify the generated echo reply. */
    for (i = 0u; i < 6u; ++i) {
        ip[i] = local_mac[i];
        ip[6u + i] = peer_mac[i];
    }
    write_be16(ip + 12u, 0x0800u);
    ip[14] = 0x45u;
    write_be16(ip + 16u, 28u);
    ip[22] = 64u;
    ip[23] = 1u;
    for (i = 0u; i < 4u; ++i) {
        ip[26u + i] = peer_ip[i];
        ip[30u + i] = local_ip[i];
    }
    sum = checksum(ip + 14u, 20u);
    write_be16(ip + 24u, sum);
    ip[34] = 8u;
    ip[35] = 0u;
    write_be16(ip + 38u, 0x1234u);
    write_be16(ip + 40u, 1u);
    sum = checksum(ip + 34u, 8u);
    write_be16(ip + 36u, sum);
    if (!ethernet_validate(ip, sizeof(ip))) return 0;
    reply_length = icmp_build_echo_reply(ip, sizeof(ip), ip_reply,
                                         sizeof(ip_reply), local_ip);
    if (reply_length != 42u || ip_reply[34] != 0u ||
        ip_reply[26] != local_ip[0] || ip_reply[30] != peer_ip[0] ||
        checksum(ip_reply + 34u, 8u) != 0u ||
        checksum(ip_reply + 14u, 20u) != 0u) return 0;

    {
        u8 encoded[256];
        u32 encoded_length = 0u;
        if (!dns_encode_name("BrightOS.example.", encoded,
                             sizeof(encoded), &encoded_length) ||
            encoded_length != 17u || encoded[0] != 7u ||
            encoded[1] != 'b' || encoded[8] != 7u ||
            encoded[9] != 'e' || encoded[16] != 0u) return 0;
        if (dns_encode_name("bad..name", encoded, sizeof(encoded),
                            &encoded_length) ||
            dns_encode_name("-bad.example", encoded, sizeof(encoded),
                            &encoded_length) ||
            dns_encode_name("bad-.example", encoded, sizeof(encoded),
                            &encoded_length) ||
            dns_encode_name("bad name.example", encoded, sizeof(encoded),
                            &encoded_length)) return 0;
    }

    /* Fragmented echo requests must not be answered. */
    write_be16(ip + 20u, 0x2000u);
    ip[24] = 0u;
    ip[25] = 0u;
    sum = checksum(ip + 14u, 20u);
    write_be16(ip + 24u, sum);
    if (icmp_build_echo_reply(ip, sizeof(ip), ip_reply,
                              sizeof(ip_reply), local_ip) != 0u) return 0;
    ip[14] = 0x65u;
    if (ethernet_validate(ip, sizeof(ip))) return 0;
    return 1;
}

int net_init(void)
{
    u32 i;
    controller_count = pci_network_controller_count();
    rtl8139_count = pci_rtl8139_count();
    e1000_count = pci_e1000_count();
    initialized = 1;
    protocol_test_passed = net_self_test();
    arp_replies = 0u;
    icmp_echo_replies = 0u;
    rtl8139_active = 0;
    e1000_active = 0;
    active_driver = 0;
    gateway_mac_valid = 0;
    dns_pending = 0;
    dns_complete = 0;
    dns_found = 0;
    for (i = 0u; i < 6u; ++i) gateway_mac[i] = 0u;
    received_frames = 0u;
    rejected_frames = 0u;
    dhcp_state = 0u;
    for (i = 0u; i < 4u; ++i) {
        ipv4_address[i] = 0u;
        subnet_mask[i] = 0u;
        gateway_address[i] = 0u;
        dns_address[i] = 0u;
        offered_address[i] = 0u;
        dhcp_server[i] = 0u;
    }

    if (rtl8139_count != 0u) {
        rtl8139_active = rtl8139_init();
        if (rtl8139_active) active_driver = 1;
    }
    if (!rtl8139_active && e1000_count != 0u) {
        e1000_active = e1000_init();
        if (e1000_active) active_driver = 2;
    }

    serial_write_dec("NET_PCI_CONTROLLERS=", controller_count);
    serial_write_dec("NET_RTL8139_CANDIDATES=", rtl8139_count);
    serial_write_dec("NET_E1000_CANDIDATES=", e1000_count);
    if (!protocol_test_passed) {
        serial_write("BRIGHTOS_NET_PROTOCOL_SELFTEST_FAILED\n");
        return 0;
    }
    serial_write("BRIGHTOS_NET_PROTOCOL_OK\n");
    if (active_driver != 0) {
        serial_write("BRIGHTOS_NET_DRIVER_ACTIVE\n");
        serial_write(active_driver == 1 ?
                     "BRIGHTOS_NET_RTL8139_ACTIVE\n" :
                     "BRIGHTOS_NET_E1000_ACTIVE\n");
        dhcp_state = 1u;
        if (!dhcp_send(1u)) {
            serial_write("BRIGHTOS_DHCP_DISCOVER_SEND_FAILED\n");
        } else {
            serial_write("BRIGHTOS_DHCP_DISCOVER_SENT\n");
        }
    } else if (controller_count == 0u) {
        serial_write("BRIGHTOS_NET_NO_PCI_CONTROLLER\n");
    } else {
        serial_write("BRIGHTOS_NET_HARDWARE_DISCOVERED_DRIVER_PENDING\n");
    }
    return 1;
}

unsigned int net_controller_count(void)
{
    return initialized ? controller_count : 0u;
}

unsigned int net_rtl8139_count(void)
{
    return initialized ? rtl8139_count : 0u;
}

unsigned int net_e1000_count(void)
{
    return initialized ? e1000_count : 0u;
}

static const char *format_ipv4(const u8 address[4])
{
    u32 i;
    u32 pos = 0u;
    for (i = 0u; i < 4u; ++i) {
        u32 n = address[i];
        u32 divisor = 100u;
        int started = 0;
        while (divisor != 0u) {
            u32 digit = n / divisor;
            if (digit != 0u || started || divisor == 1u) {
                ipv4_text[pos++] = (char)('0' + digit);
                started = 1;
            }
            n %= divisor;
            divisor /= 10u;
        }
        if (i != 3u) ipv4_text[pos++] = '.';
    }
    ipv4_text[pos] = '\0';
    return ipv4_text;
}

const char *net_ipv4_address(void)
{
    if (dhcp_state != 3u) return "DHCP PENDING";
    return format_ipv4(ipv4_address);
}

const char *net_subnet_mask(void)
{
    if (dhcp_state != 3u) return "DHCP PENDING";
    return format_ipv4(subnet_mask);
}

const char *net_gateway_address(void)
{
    if (dhcp_state != 3u) return "DHCP PENDING";
    return format_ipv4(gateway_address);
}

const char *net_dns_address(void)
{
    if (dhcp_state != 3u) return "DHCP PENDING";
    return format_ipv4(dns_address);
}

const char *net_hardware_status(void)
{
    if (!initialized) return "NOT INITIALIZED";
    if (rtl8139_active) return "RTL8139 ETHERNET ACTIVE";
    if (e1000_active) return "INTEL E1000 ETHERNET ACTIVE";
    if (controller_count == 0u) return "NO PCI NETWORK DEVICE";
    if (rtl8139_count != 0u || e1000_count != 0u) {
        return "SUPPORTED NIC FOUND, INIT FAILED";
    }
    return "NIC FOUND, DRIVER PENDING";
}

const char *net_stack_status(void)
{
    if (!protocol_test_passed) return "NETWORK SELF-TEST FAILED";
    if (dhcp_state == 3u) return "DHCP + GATEWAY ARP + ICMP + UDP DNS";
    if (active_driver != 0) return "DHCP ADDRESS REQUESTING";
    return "ETHERNET / ARP / IPV4 VALIDATION READY";
}

int net_send_frame(const unsigned char *frame, unsigned int length)
{
    if (active_driver == 1) return rtl8139_send(frame, length);
    if (active_driver == 2) return e1000_send(frame, length);
    return 0;
}


static int dns_skip_name(const u8 *packet, u32 length, u32 *offset)
{
    while (*offset < length) {
        u8 label = packet[(*offset)++];
        if (label == 0u) return 1;
        if ((label & 0xC0u) == 0xC0u) {
            if (*offset >= length) return 0;
            ++(*offset);
            return 1;
        }
        if ((label & 0xC0u) != 0u || label > 63u ||
            (u32)label > length - *offset) return 0;
        *offset += label;
    }
    return 0;
}

static int dns_encode_name(const char *hostname, u8 *output,
                            u32 capacity, u32 *encoded_length)
{
    u32 input = 0u;
    u32 output_pos = 0u;
    u32 total_name_length = 0u;
    if (hostname == (const char *)0 || output == (u8 *)0 ||
        encoded_length == (u32 *)0 || capacity < 2u) return 0;
    if (hostname[0] == '\0') return 0;

    while (hostname[input] != '\0') {
        u32 label_start = input;
        u32 label_length;
        u32 i;
        while (hostname[input] != '\0' && hostname[input] != '.') {
            unsigned char ch = (unsigned char)hostname[input];
            if (!((ch >= 'A' && ch <= 'Z') ||
                  (ch >= 'a' && ch <= 'z') ||
                  (ch >= '0' && ch <= '9') || ch == '-')) return 0;
            ++input;
        }
        label_length = input - label_start;
        if (label_length == 0u || label_length > 63u ||
            hostname[label_start] == '-' || hostname[input - 1u] == '-') return 0;
        if (total_name_length + label_length + 1u > 255u ||
            output_pos + label_length + 2u > capacity) return 0;
        output[output_pos++] = (u8)label_length;
        for (i = 0u; i < label_length; ++i) {
            unsigned char ch = (unsigned char)hostname[label_start + i];
            if (ch >= 'A' && ch <= 'Z') ch = (unsigned char)(ch - 'A' + 'a');
            output[output_pos++] = (u8)ch;
        }
        total_name_length += label_length + 1u;
        if (hostname[input] == '.') {
            ++input;
            if (hostname[input] == '\0') break;
            if (hostname[input] == '.') return 0;
        }
    }
    if (output_pos + 1u > capacity || total_name_length + 1u > 255u)
        return 0;
    output[output_pos++] = 0u;
    *encoded_length = output_pos;
    return 1;
}

static void dns_process(const u8 *frame, u32 length)
{
    const u8 *ip;
    const u8 *udp;
    const u8 *dns;
    u32 ip_header, ip_total, udp_length, dns_length, offset;
    u32 questions, answers, i;
    if (!dns_pending || length < 14u + 20u + 8u + 12u ||
        read_be16(frame + 12u) != 0x0800u) return;
    ip = frame + 14u;
    ip_header = (u32)(ip[0] & 0x0Fu) * 4u;
    ip_total = read_be16(ip + 2u);
    if ((ip[0] >> 4) != 4u || ip[9] != 17u ||
        ip_header < 20u || ip_header > 60u ||
        (read_be16(ip + 6u) & 0x3FFFu) != 0u ||
        ip_total < ip_header + 20u || ip_total > length - 14u ||
        !ipv4_equal(ip + 12u, dns_address) ||
        !ipv4_equal(ip + 16u, ipv4_address)) return;
    udp = ip + ip_header;
    udp_length = read_be16(udp + 4u);
    if (read_be16(udp) != 53u || read_be16(udp + 2u) != 49152u ||
        udp_length < 20u || udp_length > ip_total - ip_header) return;
    dns = udp + 8u;
    dns_length = udp_length - 8u;
    if (read_be16(dns) != dns_transaction_id ||
        (read_be16(dns + 2u) & 0xF800u) != 0x8000u ||
        (read_be16(dns + 2u) & 0x0200u) != 0u ||
        (read_be16(dns + 2u) & 0x000Fu) != 0u) return;
    questions = read_be16(dns + 4u);
    answers = read_be16(dns + 6u);
    if (questions != 1u || answers > 64u) return;
    offset = 12u;
    for (i = 0u; i < questions; ++i) {
        if (!dns_skip_name(dns, dns_length, &offset) ||
            offset + 4u > dns_length) return;
        offset += 4u;
    }
    for (i = 0u; i < answers; ++i) {
        u16 type, class_code, data_length;
        if (!dns_skip_name(dns, dns_length, &offset) ||
            offset + 10u > dns_length) return;
        type = read_be16(dns + offset);
        class_code = read_be16(dns + offset + 2u);
        data_length = read_be16(dns + offset + 8u);
        offset += 10u;
        if ((u32)data_length > dns_length - offset) return;
        if (type == 1u && class_code == 1u && data_length == 4u) {
            copy_ipv4(dns_result, dns + offset);
            dns_found = 1;
            dns_complete = 1;
            return;
        }
        offset += data_length;
    }
    dns_complete = 1;
}

void net_poll(void)
{
    u32 length;
    int result;
    if (active_driver == 0) return;
    do {
        length = 0u;
        if (active_driver == 1) {
            result = rtl8139_receive(receive_buffer,
                                     sizeof(receive_buffer), &length);
        } else {
            result = e1000_receive(receive_buffer,
                                   sizeof(receive_buffer), &length);
        }
        if (result > 0) {
            if (ethernet_validate(receive_buffer, length)) {
                ++received_frames;
                arp_process(receive_buffer, length);
                icmp_process(receive_buffer, length);
                dhcp_process(receive_buffer, length);
                dns_process(receive_buffer, length);
            } else {
                ++rejected_frames;
            }
        }
    } while (result > 0);

    if (active_driver == 1 && !rtl8139_is_ready()) {
        rtl8139_active = 0;
        active_driver = 0;
    } else if (active_driver == 2 && !e1000_is_ready()) {
        e1000_active = 0;
        active_driver = 0;
    }
}

unsigned int net_received_frames(void)
{
    return received_frames;
}

unsigned int net_arp_replies(void)
{
    return arp_replies;
}

unsigned int net_icmp_echo_replies(void)
{
    return icmp_echo_replies;
}


int net_dns_resolve(const char *hostname, unsigned char result[4])
{
    u8 frame[14u + 20u + 8u + 300u];
    u8 *ip = frame + 14u;
    u8 *udp = ip + 20u;
    u8 *dns = udp + 8u;
    const u8 *mac = active_mac();
    u32 position = 12u;
    u32 encoded_name_length = 0u;
    u32 i;
    u32 start_ticks;
    u32 ip_total;
    u32 frame_length;
    u16 ip_checksum;
    if (!hostname || hostname[0] == '\0' || !result ||
        dhcp_state != 3u || mac == (const u8 *)0)
        return 0;
    if ((dns_address[0] | dns_address[1] | dns_address[2] | dns_address[3]) == 0u ||
        (gateway_address[0] | gateway_address[1] |
         gateway_address[2] | gateway_address[3]) == 0u) return 0;

    if (!gateway_mac_valid) {
        if (!arp_send_request(gateway_address)) return 0;
        start_ticks = timer_ticks();
        while (!gateway_mac_valid &&
               (u32)(timer_ticks() - start_ticks) < 200u) net_poll();
        if (!gateway_mac_valid) return 0;
    }

    /* Encode a valid bounded DNS hostname before touching packet fields. */
    for (i = 0u; i < sizeof(frame); ++i) frame[i] = 0u;
    if (!dns_encode_name(hostname, dns + position,
                         sizeof(frame) - (u32)(dns + position - frame),
                         &encoded_name_length)) return 0;
    position += encoded_name_length;
    write_be16(dns, (u16)(++dns_transaction_id));
    write_be16(dns + 2u, 0x0100u);
    write_be16(dns + 4u, 1u);
    write_be16(dns + 6u, 0u);
    write_be16(dns + 8u, 0u);
    write_be16(dns + 10u, 0u);
    write_be16(dns + position, 1u);
    write_be16(dns + position + 2u, 1u);
    position += 4u;

    for (i = 0u; i < 6u; ++i) {
        frame[i] = gateway_mac[i];
        frame[6u + i] = mac[i];
    }
    write_be16(frame + 12u, 0x0800u);
    for (i = 0u; i < 20u; ++i) ip[i] = 0u;
    ip[0] = 0x45u;
    ip_total = 20u + 8u + position;
    write_be16(ip + 2u, (u16)ip_total);
    write_be16(ip + 4u, dns_transaction_id);
    write_be16(ip + 6u, 0x4000u);
    ip[8] = 64u;
    ip[9] = 17u;
    copy_ipv4(ip + 12u, ipv4_address);
    copy_ipv4(ip + 16u, dns_address);
    ip_checksum = checksum(ip, 20u);
    write_be16(ip + 10u, ip_checksum);
    write_be16(udp, 49152u);
    write_be16(udp + 2u, 53u);
    write_be16(udp + 4u, (u16)(8u + position));
    write_be16(udp + 6u, 0u);
    frame_length = 14u + ip_total;

    dns_pending = 1;
    dns_complete = 0;
    dns_found = 0;
    if (!net_send_frame(frame, frame_length)) {
        dns_pending = 0;
        return 0;
    }
    start_ticks = timer_ticks();
    while (!dns_complete && (u32)(timer_ticks() - start_ticks) < 500u)
        net_poll();
    dns_pending = 0;
    if (!dns_complete || !dns_found) return 0;
    copy_ipv4(result, dns_result);
    return 1;
}
