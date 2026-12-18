# BrightOS BRX assembler source example.
# Build with: python3 tools/brxasm.py apps/hello.brs build/hello.brx

PRINT "Hello from a BrightOS BRX application!\n"
PRINT "This code is interpreted by the BRX virtual machine.\n"
PRINT_U32 2026
MEMORY
YIELD
HALT
