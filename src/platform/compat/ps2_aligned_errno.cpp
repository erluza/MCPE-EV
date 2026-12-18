#if defined(PLATFORM_PS2) || defined(__PS2__)

// libps2ip changes .data ordering enough that PS2SDK libkernel's errno member
// can end up only 2-byte aligned.  The R5900 requires aligned 32-bit accesses,
// so provide an explicitly aligned errno definition for networking builds.
extern "C" {
__attribute__((used, externally_visible, aligned(16),
               section(".data.ps2_aligned_errno")))
int errno = 0;
}

#endif
