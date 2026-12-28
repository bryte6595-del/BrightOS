/*
 * BrightOS EHCI 2.0 host-controller core.
 * Polling-only asynchronous schedule; 32-bit DMA addresses below 4 GiB.
 */
#include "ehci.h"
#include "pci.h"
#include "dma.h"
#include "paging.h"
#include "interrupts.h"
#include "serial.h"

#define EHCI_PCI_CLASS 0x0Cu
#define EHCI_PCI_SUBCLASS 0x03u
#define EHCI_PCI_PROGIF 0x20u
#define EHCI_PCI_BAR 0u

#define EHCI_CAP_CAPLENGTH 0x00u
#define EHCI_CAP_HCSPARAMS 0x04u
#define EHCI_CAP_HCCPARAMS 0x08u

#define EHCI_OP_USBCMD 0x00u
#define EHCI_OP_USBSTS 0x04u
#define EHCI_OP_USBINTR 0x08u
#define EHCI_OP_CTRLDSSEGMENT 0x10u
#define EHCI_OP_ASYNCLISTADDR 0x18u
#define EHCI_OP_CONFIGFLAG 0x40u
#define EHCI_OP_PORTSC 0x44u

#define EHCI_CMD_RUN (1u << 0)
#define EHCI_CMD_RESET (1u << 1)
#define EHCI_CMD_ASE (1u << 5)
#define EHCI_CMD_ITC_ONE (1u << 16)
#define EHCI_STS_HALTED (1u << 12)
#define EHCI_STS_ASYNC (1u << 15)

#define EHCI_PORT_CONNECT (1u << 0)
#define EHCI_PORT_CONNECT_CHANGE (1u << 1)
#define EHCI_PORT_ENABLE (1u << 2)
#define EHCI_PORT_ENABLE_CHANGE (1u << 3)
#define EHCI_PORT_OVERCURRENT_CHANGE (1u << 5)
#define EHCI_PORT_RESET (1u << 8)
#define EHCI_PORT_POWER (1u << 12)
#define EHCI_PORT_OWNER (1u << 13)

#define EHCI_LINK_TERMINATE 1u
#define EHCI_LINK_QH 2u
#define EHCI_QTD_ACTIVE (1u << 7)
#define EHCI_QTD_HALTED (1u << 6)
#define EHCI_QTD_DBE (1u << 5)
#define EHCI_QTD_BABBLE (1u << 4)
#define EHCI_QTD_XACTERR (1u << 3)
#define EHCI_QTD_MISSED (1u << 2)
#define EHCI_QTD_CERR_3 (3u << 10)
#define EHCI_QTD_IOC (1u << 15)
#define EHCI_QTD_PID_OUT 0u
#define EHCI_QTD_PID_IN 1u
#define EHCI_QTD_PID_SETUP 2u
#define EHCI_QTD_ERROR_MASK (EHCI_QTD_HALTED | EHCI_QTD_DBE | \
                             EHCI_QTD_BABBLE | EHCI_QTD_XACTERR | \
                             EHCI_QTD_MISSED)
#define EHCI_MAX_QTDS 32u
#define EHCI_MAX_TRANSFER 2048u
#define EHCI_WAIT_TICKS 30u
#define EHCI_QH_SPEED_HIGH 2u

struct ehci_qh {
    ehci_u32 horizontal;
    ehci_u32 endpoint_characteristics;
    ehci_u32 endpoint_capabilities;
    ehci_u32 current_qtd;
    ehci_u32 next_qtd;
    ehci_u32 alternate_next_qtd;
    ehci_u32 token;
    ehci_u32 buffer[5];
    ehci_u32 extended_buffer[5];
} __attribute__((packed, aligned(32)));

struct ehci_qtd {
    ehci_u32 next;
    ehci_u32 alternate_next;
    ehci_u32 token;
    ehci_u32 buffer[5];
} __attribute__((packed, aligned(32)));



static volatile ehci_u32 *ehci_capabilities;
static volatile ehci_u32 *ehci_operational;
static ehci_u32 ehci_ports;
static int ehci_power_control;
static int ehci_ready;
static dma_buffer_t qh_dma;
static dma_buffer_t qtd_dma;
static dma_buffer_t data_dma;
static dma_buffer_t setup_dma;

static void memory_clear(void *destination, ehci_u32 length)
{
    ehci_u8 *bytes = (ehci_u8 *)destination;
    ehci_u32 index;
    for (index = 0u; index < length; ++index) bytes[index] = 0u;
}

static void memory_copy(ehci_u8 *destination, const ehci_u8 *source,
                        ehci_u32 length)
{
    ehci_u32 index;
    for (index = 0u; index < length; ++index) destination[index] = source[index];
}

static ehci_u32 cap_read(ehci_u32 offset)
{
    return ehci_capabilities[offset / 4u];
}

static ehci_u32 op_read(ehci_u32 offset)
{
    return ehci_operational[offset / 4u];
}

static void op_write(ehci_u32 offset, ehci_u32 value)
{
    ehci_operational[offset / 4u] = value;
    (void)ehci_operational[EHCI_OP_USBSTS / 4u];
}

static int wait_register(ehci_u32 offset, ehci_u32 mask,
                         ehci_u32 expected, ehci_u32 limit)
{
    ehci_u32 guard;
    for (guard = 0u; guard < limit; ++guard) {
        if ((op_read(offset) & mask) == expected) return 1;
    }
    return 0;
}

static void clear_dma(dma_buffer_t *buffer)
{
    buffer->virtual_address = (void *)0;
    buffer->physical_address = 0u;
    buffer->size = 0u;
    buffer->frame_count = 0u;
}

static void release_dma(void)
{
    dma_free(&setup_dma);
    dma_free(&data_dma);
    dma_free(&qtd_dma);
    dma_free(&qh_dma);
    clear_dma(&setup_dma);
    clear_dma(&data_dma);
    clear_dma(&qtd_dma);
    clear_dma(&qh_dma);
}

static int allocate_dma(void)
{
    clear_dma(&qh_dma);
    clear_dma(&qtd_dma);
    clear_dma(&data_dma);
    clear_dma(&setup_dma);
    if (!dma_alloc(&qh_dma, 64u, 32u, 32u) ||
        !dma_alloc(&qtd_dma, EHCI_MAX_QTDS * sizeof(struct ehci_qtd),
                   32u, 32u) ||
        !dma_alloc(&data_dma, 4096u, 4096u, 32u) ||
        !dma_alloc(&setup_dma, 64u, 64u, 32u)) {
        release_dma();
        return 0;
    }
    memory_clear(qh_dma.virtual_address, 64u);
    memory_clear(qtd_dma.virtual_address,
                 EHCI_MAX_QTDS * sizeof(struct ehci_qtd));
    memory_clear(data_dma.virtual_address, 4096u);
    memory_clear(setup_dma.virtual_address, 64u);
    return 1;
}

static ehci_u32 qh_endpoint(ehci_u8 address, ehci_u8 endpoint,
                            ehci_u16 max_packet)
{
    return (ehci_u32)(address & 0x7Fu) |
           ((ehci_u32)(endpoint & 0x0Fu) << 8) |
           (EHCI_QH_SPEED_HIGH << 12) |
           (1u << 14) | (1u << 15) |
           ((ehci_u32)(max_packet & 0x07FFu) << 16) |
           (4u << 28);
}

static ehci_u32 qtd_token(ehci_u8 pid, ehci_u32 length,
                          ehci_u8 toggle, int ioc)
{
    return EHCI_QTD_ACTIVE | EHCI_QTD_CERR_3 |
           ((ehci_u32)pid << 8) |
           (ioc ? EHCI_QTD_IOC : 0u) |
           ((length & 0x7FFFu) << 16) |
           (toggle ? 0x80000000u : 0u);
}

static void qtd_set_buffer(struct ehci_qtd *qtd, ehci_u32 physical)
{
    ehci_u32 index;
    qtd->buffer[0] = physical;
    for (index = 1u; index < 5u; ++index) qtd->buffer[index] = 0u;
}

static int pause_async_schedule(void)
{
    ehci_u32 command;
    if (!ehci_ready) return 0;
    command = op_read(EHCI_OP_USBCMD);
    op_write(EHCI_OP_USBCMD, command & ~EHCI_CMD_ASE);
    return wait_register(EHCI_OP_USBSTS, EHCI_STS_ASYNC, 0u, 1000000u);
}

static int resume_async_schedule(void)
{
    ehci_u32 command;
    if (!ehci_ready) return 0;
    command = op_read(EHCI_OP_USBCMD);
    op_write(EHCI_OP_USBCMD, command | EHCI_CMD_RUN | EHCI_CMD_ASE);
    return wait_register(EHCI_OP_USBSTS, EHCI_STS_ASYNC,
                         EHCI_STS_ASYNC, 1000000u);
}

static int run_qtd_chain(ehci_u32 count, ehci_u32 wait_ticks)
{
    struct ehci_qh *qh = (struct ehci_qh *)qh_dma.virtual_address;
    struct ehci_qtd *qtds = (struct ehci_qtd *)qtd_dma.virtual_address;
    ehci_u32 index;
    ehci_u32 guard;
    int pending = 1;

    __asm__ volatile ("" : : : "memory");
    if (!resume_async_schedule()) {
        serial_write("BRIGHTOS_EHCI_ASYNC_SCHEDULE_FAILED\n");
        return 0;
    }

    for (guard = 0u; guard < wait_ticks && pending; ++guard) {
        timer_wait_ticks(1u);
        pending = 0;
        for (index = 0u; index < count; ++index) {
            if ((qtds[index].token & EHCI_QTD_ACTIVE) != 0u) {
                pending = 1;
                break;
            }
        }
    }
    if (pending) {
        serial_write("BRIGHTOS_EHCI_TRANSFER_TIMEOUT\n");
        (void)pause_async_schedule();
        qh->next_qtd = EHCI_LINK_TERMINATE;
        qh->token = 0u;
        return 0;
    }

    for (index = 0u; index < count; ++index) {
        if ((qtds[index].token & EHCI_QTD_ERROR_MASK) != 0u) {
            serial_write_hex("BRIGHTOS_EHCI_QTD_ERROR=", qtds[index].token);
            (void)pause_async_schedule();
            qh->next_qtd = EHCI_LINK_TERMINATE;
            qh->token = 0u;
            return 0;
        }
    }

    __asm__ volatile ("" : : : "memory");
    return 1;
}

int ehci_init(void)
{
    pci_device_t device;
    pci_bar_t bar;
    ehci_u32 capability_base;
    ehci_u32 cap_length;
    ehci_u32 hcs_params;
    ehci_u32 command;
    ehci_u32 guard;

    ehci_ready = 0;
    ehci_ports = 0u;
    ehci_capabilities = (volatile ehci_u32 *)0;
    ehci_operational = (volatile ehci_u32 *)0;

    if (!pci_find_class(EHCI_PCI_CLASS, EHCI_PCI_SUBCLASS,
                        EHCI_PCI_PROGIF, 0u, &device)) return 0;
    if (!pci_get_bar(&device, EHCI_PCI_BAR, &bar) || bar.is_io ||
        bar.base < 0x10000000ull || bar.base > 0xFFFFF000ull ||
        bar.size < 0x1000ull || bar.size > 0xFFFFFFFFull ||
        bar.base + bar.size > 0x100000000ull) {
        serial_write("EHCI: invalid or unsupported BAR0.\n");
        return 0;
    }
    if (!pci_enable_device(&device, 0, 1, 1) ||
        !paging_map_mmio((ehci_u32)bar.base, (ehci_u32)bar.size)) {
        serial_write("EHCI: could not enable or map controller MMIO.\n");
        return 0;
    }

    capability_base = (ehci_u32)bar.base;
    ehci_capabilities = (volatile ehci_u32 *)capability_base;
    cap_length = *(volatile ehci_u8 *)capability_base;
    if (cap_length < 0x10u || cap_length > 0x40u ||
        cap_length + EHCI_OP_PORTSC + 4u > bar.size) {
        serial_write("EHCI: invalid capability length.\n");
        ehci_capabilities = (volatile ehci_u32 *)0;
        return 0;
    }
    ehci_operational = (volatile ehci_u32 *)(capability_base + cap_length);
    hcs_params = cap_read(EHCI_CAP_HCSPARAMS);
    ehci_ports = hcs_params & 0x0Fu;
    ehci_power_control = (hcs_params & (1u << 4)) != 0u;
    if (ehci_ports == 0u || ehci_ports > 15u ||
        cap_length + EHCI_OP_PORTSC + ehci_ports * 4u > bar.size) {
        serial_write("EHCI: invalid root-port count.\n");
        ehci_operational = (volatile ehci_u32 *)0;
        return 0;
    }

    command = op_read(EHCI_OP_USBCMD);
    op_write(EHCI_OP_USBCMD, command & ~EHCI_CMD_RUN);
    if (!wait_register(EHCI_OP_USBSTS, EHCI_STS_HALTED,
                       EHCI_STS_HALTED, 10000000u)) {
        serial_write("EHCI: controller did not halt.\n");
        return 0;
    }
    op_write(EHCI_OP_USBCMD, op_read(EHCI_OP_USBCMD) | EHCI_CMD_RESET);
    for (guard = 0u; guard < 10000000u; ++guard) {
        if ((op_read(EHCI_OP_USBCMD) & EHCI_CMD_RESET) == 0u) break;
    }
    if (guard == 10000000u || !allocate_dma()) {
        serial_write("EHCI: reset or DMA allocation failed.\n");
        return 0;
    }

    op_write(EHCI_OP_USBINTR, 0u);
    op_write(EHCI_OP_USBSTS, 0x3Fu);
    op_write(EHCI_OP_CTRLDSSEGMENT, 0u);
    op_write(EHCI_OP_ASYNCLISTADDR, qh_dma.physical_address);
    op_write(EHCI_OP_CONFIGFLAG, 1u);

    {
        struct ehci_qh *qh = (struct ehci_qh *)qh_dma.virtual_address;
        memory_clear(qh, 64u);
        qh->horizontal = qh_dma.physical_address | EHCI_LINK_QH;
        qh->endpoint_characteristics = qh_endpoint(0u, 0u, 64u);
        qh->endpoint_capabilities = 0u;
        qh->next_qtd = EHCI_LINK_TERMINATE;
        qh->alternate_next_qtd = EHCI_LINK_TERMINATE;
    }
    __asm__ volatile ("" : : : "memory");
    op_write(EHCI_OP_USBCMD, EHCI_CMD_RUN | EHCI_CMD_ASE | EHCI_CMD_ITC_ONE);
    if (!wait_register(EHCI_OP_USBSTS, EHCI_STS_HALTED, 0u, 10000000u) ||
        !wait_register(EHCI_OP_USBSTS, EHCI_STS_ASYNC,
                       EHCI_STS_ASYNC, 10000000u)) {
        serial_write("EHCI: asynchronous schedule did not start.\n");
        release_dma();
        return 0;
    }

    ehci_ready = 1;
    serial_write("BRIGHTOS_EHCI_READY\n");
    serial_write_hex("EHCI_ROOT_PORTS=", ehci_ports);
    return 1;
}

int ehci_is_ready(void)
{
    return ehci_ready;
}

ehci_u32 ehci_port_count(void)
{
    return ehci_ready ? ehci_ports : 0u;
}

int ehci_port_reset(ehci_u32 port_index)
{
    ehci_u32 port_register;
    ehci_u32 value;
    if (!ehci_ready || port_index >= ehci_ports) return 0;
    port_register = EHCI_OP_PORTSC + port_index * 4u;
    value = op_read(port_register);
    if ((value & EHCI_PORT_CONNECT) == 0u) return 0;

    value &= ~(EHCI_PORT_CONNECT_CHANGE | EHCI_PORT_ENABLE_CHANGE |
               EHCI_PORT_OVERCURRENT_CHANGE | EHCI_PORT_RESET |
               EHCI_PORT_OWNER | EHCI_PORT_ENABLE);
    if (ehci_power_control) value |= EHCI_PORT_POWER;
    op_write(port_register, value | EHCI_PORT_RESET);
    timer_wait_ticks(5u);

    value = op_read(port_register);
    value &= ~(EHCI_PORT_RESET | EHCI_PORT_CONNECT_CHANGE |
               EHCI_PORT_ENABLE_CHANGE | EHCI_PORT_OVERCURRENT_CHANGE);
    if (ehci_power_control) value |= EHCI_PORT_POWER;
    op_write(port_register, value);
    timer_wait_ticks(1u);

    value = op_read(port_register);
    if ((value & EHCI_PORT_CONNECT) == 0u) return 0;
    if ((value & EHCI_PORT_ENABLE) != 0u) {
        serial_write_hex("BRIGHTOS_EHCI_HIGH_SPEED_PORT=", port_index + 1u);
        return 1;
    }

    /* Full/low-speed devices are handed to a companion UHCI/OHCI controller. */
    value &= ~(EHCI_PORT_CONNECT_CHANGE | EHCI_PORT_ENABLE_CHANGE |
               EHCI_PORT_OVERCURRENT_CHANGE | EHCI_PORT_RESET);
    value |= EHCI_PORT_OWNER;
    if (ehci_power_control) value |= EHCI_PORT_POWER;
    op_write(port_register, value);
    serial_write_hex("BRIGHTOS_EHCI_COMPANION_HANDOFF=", port_index + 1u);
    return 0;
}

static int ehci_prepare_qh(ehci_u8 address, ehci_u8 endpoint,
                           ehci_u16 max_packet, ehci_u32 mult,
                           ehci_u32 first_qtd)
{
    struct ehci_qh *qh = (struct ehci_qh *)qh_dma.virtual_address;
    if (!pause_async_schedule()) return 0;
    memory_clear(qh, 64u);
    qh->horizontal = qh_dma.physical_address | EHCI_LINK_QH;
    qh->endpoint_characteristics = qh_endpoint(address, endpoint, max_packet);
    qh->endpoint_capabilities = (mult & 3u) << 30;
    qh->current_qtd = 0u;
    qh->next_qtd = first_qtd;
    qh->alternate_next_qtd = EHCI_LINK_TERMINATE;
    qh->token = 0u;
    return 1;
}

int ehci_control_transfer(ehci_u8 address, ehci_u8 endpoint,
                          ehci_u16 max_packet, const ehci_u8 *setup,
                          ehci_u8 *data, ehci_u32 length,
                          ehci_u32 *actual_length)
{
    struct ehci_qtd *qtds = (struct ehci_qtd *)qtd_dma.virtual_address;
    ehci_u32 data_packets;
    ehci_u32 qtd_count;
    ehci_u32 index;
    ehci_u32 offset = 0u;
    ehci_u8 data_toggle = 1u;
    ehci_u8 data_pid;
    ehci_u8 status_pid;
    ehci_u32 actual = 0u;

    if (!ehci_ready || setup == (const ehci_u8 *)0 ||
        actual_length == (ehci_u32 *)0 || max_packet == 0u ||
        max_packet > 64u || length > 1024u ||
        (length != 0u && data == (ehci_u8 *)0)) return 0;

    data_pid = (setup[0] & 0x80u) != 0u ? EHCI_QTD_PID_IN : EHCI_QTD_PID_OUT;
    status_pid = data_pid == EHCI_QTD_PID_IN ?
                 EHCI_QTD_PID_OUT : EHCI_QTD_PID_IN;
    memory_clear(qtd_dma.virtual_address,
                 EHCI_MAX_QTDS * sizeof(struct ehci_qtd));
    memory_copy((ehci_u8 *)setup_dma.virtual_address, setup, 8u);
    memory_clear(data_dma.virtual_address, 4096u);
    if (length != 0u && data_pid == EHCI_QTD_PID_OUT) {
        memory_copy((ehci_u8 *)data_dma.virtual_address, data, length);
    }

    data_packets = length == 0u ? 0u : (length + max_packet - 1u) / max_packet;
    qtd_count = data_packets + 2u;
    if (qtd_count > EHCI_MAX_QTDS) return 0;

    qtds[0].next = qtd_dma.physical_address + sizeof(struct ehci_qtd);
    qtds[0].alternate_next = EHCI_LINK_TERMINATE;
    qtds[0].token = qtd_token(EHCI_QTD_PID_SETUP, 8u, 0u, 0);
    qtd_set_buffer(&qtds[0], setup_dma.physical_address);

    for (index = 0u; index < data_packets; ++index) {
        ehci_u32 chunk = length - offset;
        ehci_u32 slot = index + 1u;
        if (chunk > max_packet) chunk = max_packet;
        qtds[slot].next = qtd_dma.physical_address +
                          (slot + 1u) * (ehci_u32)sizeof(struct ehci_qtd);
        qtds[slot].alternate_next = EHCI_LINK_TERMINATE;
        qtds[slot].token = qtd_token(data_pid, chunk, data_toggle, 0);
        qtd_set_buffer(&qtds[slot], data_dma.physical_address + offset);
        data_toggle ^= 1u;
        offset += chunk;
    }

    index = data_packets + 1u;
    qtds[index].next = EHCI_LINK_TERMINATE;
    qtds[index].alternate_next = EHCI_LINK_TERMINATE;
    qtds[index].token = qtd_token(status_pid, 0u, 1u, 1);
    qtd_set_buffer(&qtds[index], 0u);

    if (!ehci_prepare_qh(address, endpoint, max_packet, 0u, qtd_dma.physical_address)) return 0;
    __asm__ volatile ("" : : : "memory");
    if (!run_qtd_chain(qtd_count, EHCI_WAIT_TICKS)) return 0;

    *actual_length = 0u;
    for (index = 0u; index < data_packets; ++index) {
        ehci_u32 requested = (length - index * max_packet);
        ehci_u32 remaining;
        if (requested > max_packet) requested = max_packet;
        remaining = (qtds[index + 1u].token >> 16) & 0x7FFFu;
        actual += requested - remaining;
    }
    *actual_length = actual;
    if (length != 0u && data_pid == EHCI_QTD_PID_IN) {
        memory_copy(data, (const ehci_u8 *)data_dma.virtual_address, actual);
    }
    return 1;
}

static int ehci_data_transfer(ehci_u8 address, ehci_u8 endpoint,
                              ehci_u16 max_packet, ehci_u8 *toggle,
                              ehci_u8 *data, ehci_u32 length,
                              int direction_in, ehci_u32 mult,
                              ehci_u32 wait_ticks,
                              ehci_u32 *actual_length)
{
    struct ehci_qtd *qtds = (struct ehci_qtd *)qtd_dma.virtual_address;
    ehci_u32 packet_count;
    ehci_u32 index;
    ehci_u32 offset = 0u;
    ehci_u32 actual = 0u;
    ehci_u8 current_toggle;

    if (!ehci_ready || toggle == (ehci_u8 *)0 || data == (ehci_u8 *)0 ||
        actual_length == (ehci_u32 *)0 || length == 0u ||
        length > EHCI_MAX_TRANSFER || max_packet == 0u ||
        max_packet > 512u) return 0;
    packet_count = (length + max_packet - 1u) / max_packet;
    if (packet_count == 0u || packet_count > EHCI_MAX_QTDS) return 0;
    current_toggle = *toggle;

    memory_clear(qtd_dma.virtual_address,
                 EHCI_MAX_QTDS * sizeof(struct ehci_qtd));
    memory_clear(data_dma.virtual_address, 4096u);
    if (!direction_in) {
        memory_copy((ehci_u8 *)data_dma.virtual_address, data, length);
    }

    for (index = 0u; index < packet_count; ++index) {
        ehci_u32 chunk = length - offset;
        if (chunk > max_packet) chunk = max_packet;
        qtds[index].next = index + 1u < packet_count ?
            qtd_dma.physical_address +
            (index + 1u) * (ehci_u32)sizeof(struct ehci_qtd) :
            EHCI_LINK_TERMINATE;
        qtds[index].alternate_next = EHCI_LINK_TERMINATE;
        qtds[index].token = qtd_token(direction_in ? EHCI_QTD_PID_IN :
                                      EHCI_QTD_PID_OUT,
                                      chunk, current_toggle,
                                      index + 1u == packet_count);
        qtd_set_buffer(&qtds[index], data_dma.physical_address + offset);
        current_toggle ^= 1u;
        offset += chunk;
    }

    if (!ehci_prepare_qh(address, (ehci_u8)(endpoint & 0x0Fu),
                         max_packet, mult, qtd_dma.physical_address)) return 0;
    __asm__ volatile ("" : : : "memory");
    if (!run_qtd_chain(packet_count, wait_ticks)) return 0;

    *actual_length = 0u;
    for (index = 0u; index < packet_count; ++index) {
        ehci_u32 requested = length - index * max_packet;
        ehci_u32 remaining;
        if (requested > max_packet) requested = max_packet;
        remaining = (qtds[index].token >> 16) & 0x7FFFu;
        actual += requested - remaining;
    }
    *actual_length = actual;
    if (actual != length) {
        serial_write_hex("BRIGHTOS_EHCI_ACTUAL_BYTES=", actual);
        serial_write_hex("BRIGHTOS_EHCI_EXPECTED_BYTES=", length);
    }
    *toggle ^= (ehci_u8)(packet_count & 1u);
    if (direction_in) {
        memory_copy(data, (const ehci_u8 *)data_dma.virtual_address, actual);
    }
    return actual == length;
}

int ehci_bulk_transfer(ehci_u8 address, ehci_u8 endpoint,
                       ehci_u16 max_packet, ehci_u8 *toggle,
                       ehci_u8 *data, ehci_u32 length, int direction_in,
                       ehci_u32 *actual_length)
{
    return ehci_data_transfer(address, endpoint, max_packet, toggle,
                              data, length, direction_in, 0u, EHCI_WAIT_TICKS, actual_length);
}

int ehci_interrupt_in(ehci_u8 address, ehci_u8 endpoint,
                      ehci_u16 max_packet, ehci_u8 *toggle,
                      ehci_u8 *data, ehci_u32 length,
                      ehci_u32 *actual_length)
{
    int result = ehci_data_transfer(address, endpoint, max_packet, toggle,
                                    data, length, 1, 1u, 1u, actual_length);
    return result || (actual_length != (ehci_u32 *)0 && *actual_length != 0u);
}
