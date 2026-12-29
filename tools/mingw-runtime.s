# LLVM's x64 MSVC target uses the MS spelling of the Windows stack probe.
# The MinGW-w64 version preserves RAX and probes without adjusting RSP.
.text
.globl __chkstk
__chkstk:
    jmp ___chkstk_ms
.data
.globl _fltused
_fltused:
    .long 0x9875
