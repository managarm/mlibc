#ifndef _TIME_H
#define _TIME_H

#include <mlibc-config.h>

#include <bits/null.h>
#include <bits/size_t.h>
#include <bits/ansi/time_t.h>
#include <bits/ansi/timespec.h>

/* [7.27.1] Components of time */

#define CLOCKS_PER_SEC ((clock_t)1000000)

#define TIME_UTC 1

/* POSIX extensions. */
#if defined(__MLIBC_POSIX1993)
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define CLOCK_PROCESS_CPUTIME_ID 2
#define CLOCK_THREAD_CPUTIME_ID 3
#define CLOCK_MONOTONIC_RAW 4
#define CLOCK_REALTIME_COARSE 5
#define CLOCK_MONOTONIC_COARSE 6
#define CLOCK_BOOTTIME 7
#define CLOCK_REALTIME_ALARM 8
#define CLOCK_BOOTTIME_ALARM 9
#define CLOCK_TAI 11
#endif /* defined(__MLIBC_POSIX1993) */

#ifdef __cplusplus
extern "C" {
#endif

/* [7.27.1] Components of time */

#include <bits/ansi/clock_t.h>
#include <bits/ansi/tm.h>

#ifndef __MLIBC_ABI_ONLY

/* [7.27.2] Time manipulation functions */

clock_t clock(void);
double difftime(time_t __a, time_t __b);
time_t mktime(struct tm *__ptr);
time_t time(time_t *__timer);
int timespec_get(struct timespec *__ptr, int __base);

/* [7.27.3] Time conversion functions */

char *asctime(const struct tm *__ptr);
char *ctime(const time_t *__timer);
struct tm *gmtime(const time_t *__timer);
struct tm *localtime(const time_t *__timer);
size_t strftime(char *__restrict __dest, size_t __max_size,
		const char *__restrict __format, const struct tm *__restrict __ptr);

#if defined(__MLIBC_POSIX1) || defined(__MLIBC_ISOC23)
struct tm *gmtime_r(const time_t *__restrict __timer, struct tm *__restrict __result);
struct tm *localtime_r(const time_t *__timer, struct tm *__buf);
#endif /* defined(__MLIBC_POSIX1) || defined(__MLIBC_ISOC23) */

#if defined(_DEFAULT_SOURCE) || __MLIBC_POSIX1
void tzset(void);
#endif

#endif /* !__MLIBC_ABI_ONLY */

#ifdef __cplusplus
}
#endif

/* POSIX extensions. */

#if __MLIBC_POSIX_OPTION
#	include <bits/posix/posix_time.h>
#	include <bits/posix/timer_t.h>
#endif /* __MLIBC_POSIX_OPTION */

#include <abi-bits/clockid_t.h>

#define TIMER_ABSTIME 1

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __MLIBC_ABI_ONLY

#if defined(_DEFAULT_SOURCE) || __MLIBC_XOPEN
extern int daylight;
extern long timezone;
#endif

#if defined(_DEFAULT_SOURCE) || __MLIBC_POSIX1
extern char *tzname[2];
#endif

#if defined(__MLIBC_POSIX1993)
int nanosleep(const struct timespec *__req, struct timespec *__rem);
int clock_getres(clockid_t __clockid, struct timespec *__res);
int clock_gettime(clockid_t __clockid, struct timespec *__res);
int clock_settime(clockid_t __clockid, const struct timespec *__time);
#endif /* defined(__MLIBC_POSIX1993) */

#if defined(__MLIBC_XOPEN2K)
int clock_nanosleep(clockid_t __clockid, int __flags, const struct timespec *__req, struct timespec *__rem);
#endif /* defined(__MLIBC_XOPEN2K) */

#if defined(_DEFAULT_SOURCE) || (__MLIBC_POSIX1 && !__MLIBC_POSIX2024)
char *asctime_r(const struct tm *__tm, char *__buf);
char *ctime_r(const time_t *__timer, char *__buf);
#endif

#if __MLIBC_POSIX_OPTION
#if __MLIBC_XOPEN
char *strptime(const char *__restrict __buf, const char *__restrict __format,
		struct tm *__restrict __tm);
#endif /* __MLIBC_XOPEN */

#include <abi-bits/pid_t.h>
int clock_getcpuclockid(pid_t __pid, clockid_t *__clockid);
#endif /* __MLIBC_POSIX_OPTION */

#endif /* !__MLIBC_ABI_ONLY */

#ifdef __cplusplus
}
#endif

/* GNU extensions. */

#ifdef __cplusplus
extern "C" {
#endif

#ifndef __MLIBC_ABI_ONLY

#if defined(_DEFAULT_SOURCE)
time_t timelocal(struct tm *__tm);
time_t timegm(struct tm *__tm);
#endif /* defined(_DEFAULT_SOURCE) */

#endif /* !__MLIBC_ABI_ONLY */

#ifdef __cplusplus
}
#endif

#endif /* _TIME_H */
