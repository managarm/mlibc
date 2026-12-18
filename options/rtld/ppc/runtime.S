#include <mlibc-asm/helpers.h>

// These helpers work before GOT relocation. Their PC-relative literals are
// resolved by the static linker, and need no dynamic relocation at runtime.
// Each returns the run-time address of \symbol, computed as the address of the
// literal's own location plus the link-time distance to \symbol.
.macro pcrel_helper name, symbol
	.global \name
	.hidden \name
	.type \name, @function
\name:
	mflr 11
	bl 1f
1:	mflr 3
	lwz 0, 2f - 1b(3)
	add 3, 3, 0
	mtlr 11
	blr
2:	.long \symbol - 1b
	.size \name, . - \name
.endm

pcrel_helper __mlibcPpcLdsoBase, __ehdr_start
pcrel_helper __mlibcPpcDynamic, _DYNAMIC

// PPC32 has no TLS descriptor relocations; its __tls_get_addr call uses the
// generic runtime. PLT symbols are resolved eagerly by the loader.
GNU_STACK_NOTE()
