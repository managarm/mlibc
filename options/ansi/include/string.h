#ifndef _STRING_H
#define _STRING_H

#include <mlibc-config.h>
#include <bits/null.h>
#include <bits/size_t.h>

#ifdef __cplusplus
/* Tell C++ standard library wrappers (e.g. libc++) that this header
 * provides the const-correct C++ overloads for the search functions. */
#define __CORRECT_ISO_CPP_STRING_H_PROTO
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __MLIBC_ABI_ONLY

/* [7.24.2] Copying functions */

void *memcpy(void *__restrict __dest, const void *__restrict __src, size_t __size);
void *memmove(void *__dest, const void *__src, size_t __size);
char *strcpy(char *__restrict __dest, const char *__src);
char *strncpy(char *__restrict __dest, const char *__src, size_t __max_size);

/* [7.24.3] Concatenation functions */

char *strcat(char *__restrict __dest, const char *__restrict __src);
char *strncat(char *__restrict __dest, const char *__restrict __src, size_t __max_size);

/* [7.24.4] Comparison functions */

int memcmp(const void *__a, const void *__b, size_t __size);
int strcmp(const char *__a, const char *__b);
int strcoll(const char *__a, const char *__b);
int strncmp(const char *__a, const char *__b, size_t __max_size);
size_t strxfrm(char *__restrict __dest, const char *__restrict __src, size_t __max_size);

/* [7.24.5] Search functions */

#ifdef __cplusplus
/* The C++ standard requires const-correct overloads for the search
 * functions below. The const overloads are the real library functions;
 * The mutable overloads exist only for overload resolution and resolve
 * to the same symbol. */
extern "C++" {

const void *memchr(const void *__s, int __c, size_t __size) __asm__("memchr");
void *memchr(void *__s, int __c, size_t __size) __asm__("memchr");
const char *strchr(const char *__s, int __c) __asm__("strchr");
char *strchr(char *__s, int __c) __asm__("strchr");
const char *strpbrk(const char *__s, const char *__chrs) __asm__("strpbrk");
char *strpbrk(char *__s, const char *__chrs) __asm__("strpbrk");
const char *strrchr(const char *__s, int __c) __asm__("strrchr");
char *strrchr(char *__s, int __c) __asm__("strrchr");
const char *strstr(const char *__pattern, const char *__s) __asm__("strstr");
char *strstr(char *__pattern, const char *__s) __asm__("strstr");

}
#else
void *memchr(const void *__s, int __c, size_t __size);
char *strchr(const char *__s, int __c);
char *strpbrk(const char *__s, const char *__chrs);
char *strrchr(const char *__s, int __c);
char *strstr(const char *__pattern, const char *__s);
#endif
size_t strcspn(const char *__s, const char *__chrs);
size_t strspn(const char *__s, const char *__chrs);
char *strtok(char *__restrict __s, const char *__restrict __delimiter);

/* This is a GNU extension. */
#if defined(_DEFAULT_SOURCE)
#ifdef __cplusplus
extern "C++" {

const char *strchrnul(const char *__s, int __c) __asm__("strchrnul");
char *strchrnul(char *__s, int __c) __asm__("strchrnul");

}
#else
char *strchrnul(const char *__s, int __c);
#endif
#endif /* defined(_DEFAULT_SOURCE) */

/* [7.24.6] Miscellaneous functions */

void *memset(void *__dest, int __c, size_t __size);
char *strerror(int __errnum);
size_t strlen(const char *__s);

#endif /* !__MLIBC_ABI_ONLY */

#if __MLIBC_POSIX_OPTION && defined(_DEFAULT_SOURCE)
#include <strings.h>
#endif

#ifndef __MLIBC_ABI_ONLY

/* POSIX extensions. */
#if defined(_GNU_SOURCE)
char *strerror_r(int __errnum, char *__buffer, size_t __size) __asm__("__gnu_strerror_r");
#elif defined(__MLIBC_XOPEN2K)
int strerror_r(int __errnum, char *__buffer, size_t __size);
#endif

/* Handling the basename mess:
 * If <libgen.h> is included *at all*, we use the XPG-defined basename
 * implementation, otherwise, we use the GNU one. Since our ABI previously
 * provided the XPG one under basename, we'll have to diverge from GNU here and
 * provide __mlibc_gnu_basename instead.
 */
#if __MLIBC_GLIBC_OPTION && defined(_GNU_SOURCE) && !defined(basename)
char *__mlibc_gnu_basename_c(const char *__path);

# ifdef __cplusplus
extern "C++" {
static inline const char *__mlibc_gnu_basename(const char *__path) {
	return __mlibc_gnu_basename_c(__path);
}
static inline char *__mlibc_gnu_basename(char *__path) {
	return __mlibc_gnu_basename_c(__path);
}
}
# else
#  define __mlibc_gnu_basename __mlibc_gnu_basename_c
# endif

#define basename __mlibc_gnu_basename
#endif

#endif /* !__MLIBC_ABI_ONLY */

#ifdef __cplusplus
}
#endif

#if __MLIBC_POSIX_OPTION
#	include <bits/posix/posix_string.h>
#endif
#if __MLIBC_GLIBC_OPTION
#	include <bits/glibc/glibc_string.h>
#endif

#endif /* _STRING_H */
