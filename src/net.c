/*
 * BrightOS Ethernet frame layer.
 * Device-independent validation and polling for supported NIC drivers.
 */
#include "net.h"
#include "pci.h"
#include "serial.h"
#include "rtl8139.h"
#include "e1000.h"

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

static u16 read_be16(const u8 *p)
{
    return (u16)(((u16)p[0] << 8) | p[1]);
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

int net_self_test(void)
{
    u8 arp[42] = {0};
    u8 ip[34] = {0};
    u16 sum;
    arp[12] = 0x08u; arp[13] = 0x06u;
    arp[14] = 0x00u; arp[15] = 0x01u;
    arp[16] = 0x08u; arp[17] = 0x00u;
    arp[18] = 6u; arp[19] = 4u;
    arp[20] = 0u; arp[21] = 1u;
    if (!ethernet_validate(arp, sizeof(arp))) return 0;
    arp[18] = 5u;
    if (ethernet_validate(arp, sizeof(arp))) return 0;
    ip[12] = 0x08u; ip[13] = 0x00u;
    ip[14] = 0x45u;
    ip[16] = 0u; ip[17] = 20u;
    ip[22] = 64u; ip[23] = 1u;
    sum = checksum(ip + 14u, 20u);
    ip[24] = (u8)(sum >> 8); ip[25] = (u8)sum;
    if (!ethernet_validate(ip, sizeof(ip))) return 0;
    ip[14] = 0x65u;
    if (ethernet_validate(ip, sizeof(ip))) return 0;
    return 1;
}

int net_init(void)
{
    controller_count = pci_network_controller_count();
    rtl8139_count = pci_rtl8139_count();
    e1000_count = pci_e1000_count();
    initialized = 1;
    protocol_test_passed = net_self_test();
    rtl8139_active = 0;
    e1000_active = 0;
    active_driver = 0;
    received_frames = 0u;
    rejected_frames = 0u;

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

const char *net_ipv4_address(void)
{
    return "NOT CONFIGURED";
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
    return protocol_test_passed ?
           "ETHERNET / ARP / IPV4 VALIDATION READY" :
           "NETWORK SELF-TEST FAILED";
}

int net_send_frame(const unsigned char *frame, unsigned int length)
{
    if (active_driver == 1) return rtl8139_send(frame, length);
    if (active_driver == 2) return e1000_send(frame, length);
    return 0;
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
