
#ifndef _MLIBC_INTERNAL_SSIZE_T_H
#define _MLIBC_INTERNAL_SSIZE_T_H

/* Match the compiler's signed pointer-difference type, including targets
   whose 32-bit size_t is unsigned long rather than unsigned int. */
typedef __PTRDIFF_TYPE__ ssize_t;

#endif /* _MLIBC_INTERNAL_SSIZE_T_H */

