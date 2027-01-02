#include <stddef.h>
#include <stdint.h>
#include <setjmp.h>
#include <mlibc-asm/jmp_buf.h>

static_assert(offsetof(__mlibc_jmpbuf_register_state, __sp) == 0);
static_assert(offsetof(__mlibc_jmpbuf_register_state, __lr) == 4);
static_assert(offsetof(__mlibc_jmpbuf_register_state, __cr) == 8);
static_assert(offsetof(__mlibc_jmpbuf_register_state, __r2) == 12);
static_assert(offsetof(__mlibc_jmpbuf_register_state, __gprs) == 16);
static_assert(offsetof(__mlibc_jmpbuf_register_state, __fprs) == 96);
static_assert(sizeof(__mlibc_jmpbuf_register_state) == 240);
static_assert(offsetof(__jmp_buf, __savesigs) == JMP_BUF_SAVESIGS_OFFSET);
static_assert(sizeof(int_fast16_t) == 4);
static_assert(INT_FAST16_MAX == INT32_MAX);
static_assert(sizeof(uint_fast16_t) == 4);
static_assert(UINT_FAST16_MAX == UINT32_MAX);
