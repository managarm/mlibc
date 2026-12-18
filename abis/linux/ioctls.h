#ifndef _ABIBITS_IOCTLS_H
#define _ABIBITS_IOCTLS_H

#include <mlibc-config.h>

#if __MLIBC_LINUX_OPTION
#include <asm/ioctls.h>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wvariadic-macros"
#pragma GCC diagnostic ignored "-Wpedantic"
#   include <linux/sockios.h>
#pragma GCC diagnostic pop
#endif /* __MLIBC_LINUX_OPTION */

#endif /* _ABIBITS_IOCTLS_H */
