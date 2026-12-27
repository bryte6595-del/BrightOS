BITS 32
ORG 0xC0000054

start:
    ; Confirm the published ABI before using filesystem calls.
    mov eax, 4
    int 0x80
    cmp eax, 0x00010000
    jne failed

    ; List the FAT16 root into the writable user stack and print it.
    mov esp, 0xFFFFF000
    sub esp, 512
    mov eax, 5
    mov ebx, esp
    mov ecx, 512
    int 0x80
    cmp eax, 0xFFFFFFFF
    je failed
    mov edx, eax
    mov eax, 3
    mov ebx, esp
    mov ecx, edx
    int 0x80

    ; Create/replace a file using a read-only user data segment as input.
    mov eax, 7
    mov ebx, filename
    mov ecx, file_payload
    mov edx, file_payload_end - file_payload
    int 0x80
    cmp eax, file_payload_end - file_payload
    jne failed

    ; Read it back into writable user stack memory and print the result.
    mov eax, 6
    mov ebx, filename
    lea ecx, [esp + 256]
    mov edx, 256
    int 0x80
    cmp eax, file_payload_end - file_payload
    jne failed
    mov edx, eax
    mov eax, 3
    lea ebx, [esp + 256]
    mov ecx, edx
    int 0x80

    ; A root listing that cannot fit must fail without partial output.
    mov eax, 5
    mov ebx, esp
    mov ecx, 1
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; A file-read capacity smaller than the file must fail.
    mov eax, 6
    mov ebx, filename
    lea ecx, [esp + 256]
    mov edx, 1
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Transfers larger than the 4 KiB ABI limit must be rejected.
    mov eax, 7
    mov ebx, filename
    mov ecx, file_payload
    mov edx, 4097
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Invalid root-list output must be rejected without a page fault.
    mov eax, 5
    mov ebx, 0xC1000000
    mov ecx, 512
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Invalid read destination must be rejected without a page fault.
    mov eax, 6
    mov ebx, filename
    mov ecx, 0xC1000000
    mov edx, 256
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Read-only executable mappings must not be accepted as output buffers.
    mov eax, 5
    mov ebx, success_message
    mov ecx, 512
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    mov eax, 6
    mov ebx, filename
    mov ecx, success_message
    mov edx, 256
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Invalid write source must be rejected before touching the filesystem.
    mov eax, 7
    mov ebx, filename
    mov ecx, 0xC1000000
    mov edx, 4
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Invalid filename pointer must also be rejected safely.
    mov eax, 6
    mov ebx, 0xC1000000
    mov ecx, esp
    mov edx, 64
    int 0x80
    cmp eax, 0xFFFFFFFF
    jne failed

    ; Report success through the same bounded console syscall.
    mov eax, 3
    mov ebx, success_message
    mov ecx, success_message_end - success_message
    int 0x80
    mov eax, 2
    int 0x80

failed:
    mov eax, 3
    mov ebx, failure_message
    mov ecx, failure_message_end - failure_message
    int 0x80
.hang:
    jmp .hang

filename db 'R3TEST.TXT', 0
file_payload db 'BrightOS Ring 3 filesystem syscalls OK', 10
file_payload_end:
success_message db 'BRIGHTOS_RING3_FS_SYSCALLS_OK', 10
success_message_end:
failure_message db 'BRIGHTOS_RING3_FS_SYSCALLS_FAILED', 10
failure_message_end:
