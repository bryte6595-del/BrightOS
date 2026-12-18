/*
 * BrightOS BRX bytecode loader and interpreter.
 *
 * BRX programs run inside a bounded kernel interpreter. They are not native
 * machine-code binaries and do not run in a hardware-protected user mode.
 */

#include "brx.h"
#include "fat16.h"
#include "console.h"
#include "serial.h"
#include "pmm.h"
#include "tasking.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#define BRX_HEADER_SIZE 20u
#define BRX_VERSION 1u
#define BRX_FILE_CAPACITY 4096u
#define BRX_MAX_INSTRUCTIONS 4096u

#define BRX_OP_PRINT 0x01u
#define BRX_OP_PRINT_U32 0x02u
#define BRX_OP_MEMORY 0x03u
#define BRX_OP_YIELD 0x04u
#define BRX_OP_CLEAR 0x05u
#define BRX_OP_HALT 0xFFu

static u8 program_buffer[BRX_FILE_CAPACITY];

static u16 read_u16(const u8 *bytes)
{
    return (u16)((u16)bytes[0] | ((u16)bytes[1] << 8));
}

static u32 read_u32(const u8 *bytes)
{
    return (u32)bytes[0] |
           ((u32)bytes[1] << 8) |
           ((u32)bytes[2] << 16) |
           ((u32)bytes[3] << 24);
}

static void brx_write(const char *message)
{
    console_write(message);
    serial_write(message);
}

static void brx_write_dec(const char *label, u32 value)
{
    char digits[11];
    u32 count = 0u;

    brx_write(label);
    if (value == 0u) {
        brx_write("0");
    } else {
        while (value != 0u && count < sizeof(digits)) {
            digits[count++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
        while (count > 0u) {
            char character[2];
            character[0] = digits[--count];
            character[1] = '\0';
            brx_write(character);
        }
    }
    brx_write("\n");
}

static int make_brx_filename(const char *name, char output[13])
{
    u32 length = 0u;
    int has_extension = 0;

    if (name == (const char *)0 || name[0] == '\0') {
        return 0;
    }

    while (name[length] != '\0' && length < 12u) {
        output[length] = name[length];
        if (name[length] == '.') {
            has_extension = 1;
        }
        ++length;
    }

    if (name[length] != '\0') {
        return 0;
    }

    if (!has_extension) {
        if (length + 4u > 12u) {
            return 0;
        }
        output[length++] = '.';
        output[length++] = 'B';
        output[length++] = 'R';
        output[length++] = 'X';
    }

    output[length] = '\0';
    return 1;
}

static u32 checksum_bytes(const u8 *bytes, u32 length)
{
    u32 checksum = 0u;
    u32 index;

    for (index = 0u; index < length; ++index) {
        checksum += bytes[index];
    }

    return checksum;
}

int brx_run_file(const char *name)
{
    fat16_file_t file;
    char filename[13];
    u32 bytes_read;
    u32 code_size;
    u32 entry_offset;
    u32 expected_checksum;
    u32 instruction_count = 0u;
    const u8 *instruction;
    const u8 *code_end;
    int found;

    if (!make_brx_filename(name, filename)) {
        brx_write("BRX: invalid 8.3 application name.\n");
        return 0;
    }

    found = fat16_find_root(filename, &file);
    if (found <= 0) {
        brx_write(found == 0 ? "BRX: application not found.\n" :
                              "BRX: filesystem read error.\n");
        return 0;
    }

    if (!fat16_read_file(&file, program_buffer,
                         sizeof(program_buffer), &bytes_read) ||
        bytes_read < BRX_HEADER_SIZE) {
        brx_write("BRX: application file is too large or unreadable.\n");
        return 0;
    }

    if (program_buffer[0] != 'B' || program_buffer[1] != 'R' ||
        program_buffer[2] != 'X' || program_buffer[3] != '1' ||
        read_u16(&program_buffer[4]) != BRX_VERSION ||
        read_u16(&program_buffer[6]) != BRX_HEADER_SIZE) {
        brx_write("BRX: invalid magic, version, or header size.\n");
        return 0;
    }

    code_size = read_u32(&program_buffer[8]);
    entry_offset = read_u32(&program_buffer[12]);
    expected_checksum = read_u32(&program_buffer[16]);

    if (code_size == 0u ||
        code_size != bytes_read - BRX_HEADER_SIZE ||
        entry_offset >= code_size ||
        checksum_bytes(&program_buffer[BRX_HEADER_SIZE], code_size) !=
            expected_checksum) {
        brx_write("BRX: invalid code length, entry point, or checksum.\n");
        return 0;
    }

    instruction = &program_buffer[BRX_HEADER_SIZE + entry_offset];
    code_end = &program_buffer[BRX_HEADER_SIZE + code_size];

    brx_write("BRX: starting application.\n");

    while (instruction < code_end &&
           instruction_count < BRX_MAX_INSTRUCTIONS) {
        u8 opcode = *instruction++;
        ++instruction_count;

        if (opcode == BRX_OP_PRINT) {
            u32 length;
            char text[256];
            u32 index;

            if (instruction >= code_end) {
                brx_write("BRX: truncated PRINT instruction.\n");
                return 0;
            }

            length = *instruction++;
            if ((u32)(code_end - instruction) < length) {
                brx_write("BRX: PRINT string exceeds program bounds.\n");
                return 0;
            }

            for (index = 0u; index < length; ++index) {
                text[index] = (char)instruction[index];
            }
            text[length] = '\0';
            brx_write(text);
            instruction += length;
        } else if (opcode == BRX_OP_PRINT_U32) {
            u32 value;

            if ((u32)(code_end - instruction) < 4u) {
                brx_write("BRX: truncated PRINT_U32 instruction.\n");
                return 0;
            }

            value = read_u32(instruction);
            instruction += 4u;
            brx_write_dec("BRX number: ", value);
        } else if (opcode == BRX_OP_MEMORY) {
            brx_write_dec("BRX free frames: ", pmm_free_frames());
        } else if (opcode == BRX_OP_YIELD) {
            task_yield();
        } else if (opcode == BRX_OP_CLEAR) {
            console_clear();
        } else if (opcode == BRX_OP_HALT) {
            brx_write("BRX: application exited.\n");
            serial_write("BRIGHTOS_BRX_APP_OK\n");
            return 1;
        } else {
            brx_write("BRX: unknown opcode.\n");
            return 0;
        }
    }

    brx_write(instruction_count >= BRX_MAX_INSTRUCTIONS ?
              "BRX: instruction budget exceeded.\n" :
              "BRX: program ended without HALT.\n");
    return 0;
}
