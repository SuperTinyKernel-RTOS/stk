/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/time.h>
#include <errno.h>
#include <string.h>
#include <stdint.h>

#include "stk_semihosting.h"

#if !defined(STK_TRACE_SEMIHOSTING_DEBUG) && !defined(STK_TRACE_SEMIHOSTING)
    #define STK_TRACE_SEMIHOSTING_DEBUG
#endif

/*! \file  semihosting.c
    \brief RISC-V semihosting back-end of the C library (console output and input through the debugger).
    \note  Not implemented calls (marked "TO-DO") stop the CPU with SEMIHOSTING_UNIMPLEMENTED() or return an error.
    \see   https://github.com/riscv-software-src/riscv-semihosting/blob/main/riscv-semihosting-spec.adoc
*/

/*! \def   SEMIHOSTING_WEAK
    \brief Weak definition which survives LTO (libc references the stubs): the application can provide a real
           implementation instead (for example a UART back-end of _write).
*/
#define SEMIHOSTING_WEAK __attribute__ ((weak, used))

extern int _open(const char *path, int oflag, ...);
extern int _close(int fildes);
extern ssize_t _read(int fildes, void* buf, size_t nbyte);
extern ssize_t _write(int fildes, const void* buf, size_t nbyte);
extern off_t _lseek(int fildes, off_t offset, int whence);
extern int _fstat(int fildes, struct stat *buf);
extern int _isatty(int fildes);
extern pid_t _getpid(void);
extern int _kill(pid_t pid, int sig);
extern int _gettimeofday(struct timeval *tv, void *tz);
extern int putchar(int c);
extern int getchar(void);
extern time_t time(time_t *_timer);

/*! \name  Semihosting operations.
    \see   https://wiki.segger.com/Semihosting
*/
#define SEMIHOSTING_SYS_OPEN            (0x01)
#define SEMIHOSTING_SYS_CLOSE           (0x02)
#define SEMIHOSTING_SYS_WRITEC          (0x03)
#define SEMIHOSTING_SYS_WRITE0          (0x04)
#define SEMIHOSTING_SYS_WRITE           (0x05)
#define SEMIHOSTING_SYS_READ            (0x06)
#define SEMIHOSTING_SYS_READC           (0x07)
#define SEMIHOSTING_SYS_ISERROR         (0x08)
#define SEMIHOSTING_SYS_ISTTY           (0x09)
#define SEMIHOSTING_SYS_SEEK            (0x0A)
#define SEMIHOSTING_SYS_FLEN            (0x0C)
#define SEMIHOSTING_SYS_TMPNAM          (0x0D)
#define SEMIHOSTING_SYS_REMOVE          (0x0E)
#define SEMIHOSTING_SYS_RENAME          (0x0F)
#define SEMIHOSTING_SYS_CLOCK           (0x10)
#define SEMIHOSTING_SYS_TIME            (0x11)
#define SEMIHOSTING_SYS_SYSTEM          (0x12)
#define SEMIHOSTING_SYS_ERRNO           (0x13)
#define SEMIHOSTING_SYS_GET_CMDLINE     (0x15)
#define SEMIHOSTING_SYS_HEAPINFO        (0x16)
#define SEMIHOSTING_EnterSVC            (0x17)
#define SEMIHOSTING_ReportException     (0x18)
#define SEMIHOSTING_SYS_EXIT_EXTENDED   (0x20)
#define SEMIHOSTING_SYS_ELAPSED         (0x30)
#define SEMIHOSTING_SYS_TICKFREQ        (0x31)

#define SEMIHOSTING_APPLICATION_EXIT    (0x20026U)

/*! \def   SEMIHOSTING_UNIMPLEMENTED
    \brief Stops the CPU (idle state) in a call which is not implemented yet.
*/
#define SEMIHOSTING_UNIMPLEMENTED() do { __asm volatile("wfi"); } while(1)

/*! \brief     Call the host (debugger) using the RISC-V semihosting protocol.
    \param[in] reason: Semihosting operation, see SEMIHOSTING_SYS_xxx.
    \param[in] arg:    Pointer to the operation parameters (operation specific).
    \note      The marker sequence (slli, ebreak, srai) must be made of 32-bit wide instructions, compressed
                16-bit instructions are not allowed, therefore the sequence is emitted with \c norvc.
    \see       https://github.com/riscv-software-src/riscv-semihosting/blob/main/riscv-semihosting-spec.adoc
    \return    Return value of the call.
*/
static inline __attribute__((always_inline)) int32_t stk_semihosting_call(int32_t reason, const void *arg)
{
    register int32_t value __asm("a0") = reason;
    register const void *parg __asm("a1") = arg;

    __asm volatile(
    " .option push          \n"
    " .option norvc         \n" // slli, ebreak, srai "instructions must be 32-bit-wide instructions, they may not be compressed 16-bit instructions"
    " .balign 16            \n"
    " slli zero, zero, 0x1f \n" // entry NOP
    " ebreak                \n" // break to debugger
    " srai zero, zero, 0x7  \n" // NOP encoding the semihosting call number 7
    " .option pop           \n"

    : "=r" (value)            /* output */
    : "0" (value), "r" (parg) /* input */
    : "memory"                /* clobber */
    );

    return value;
}

__attribute__((noreturn)) void stk_semihosting_exit(int code)
{
    const uintptr_t args[2] = { SEMIHOSTING_APPLICATION_EXIT, (uintptr_t)code };
    (void)stk_semihosting_call(SEMIHOSTING_SYS_EXIT_EXTENDED, args);

    for (;;) { __asm volatile("wfi"); }
}

/*! \brief     Write a null-terminated string to the host console.
    \param[in] buf: String.
*/
ssize_t stk_semihosting_puts(const char *buf, size_t nbyte)
{
#if defined(STK_TRACE_SEMIHOSTING_DEBUG)

    // SYS_WRITE0 takes a null-terminated string: send the data in chunks with a terminator appended.
    // Not all debuggers show it (SEGGER J-Link GDB server does not), use the default STDOUT channel then.
    char chunk[32];
    size_t left = nbyte;

    while (left != 0U)
    {
        const size_t n = (left < (sizeof(chunk) - 1U)) ? left : (sizeof(chunk) - 1U);

        memcpy(chunk, buf, n);
        chunk[n] = '\0';
        stk_semihosting_call(SEMIHOSTING_SYS_WRITE0, chunk);

        buf  += n;
        left -= n;
    }

    return (ssize_t)nbyte;

#elif defined(STK_TRACE_SEMIHOSTING)

    // Semihosting STDOUT: the special file ":tt" is opened once and written with SYS_WRITE. The host forwards it
    // to the console of the debugger (Eclipse console with SEGGER J-Link and OpenOCD), the output is shown per line.
    static int handle = 0;
    const void *block[3];
    int ret;

    if (handle == 0)
    {
        block[0] = ":tt";
        block[1] = (const void *)4U;                          // mode "w"
        block[2] = (const void *)(sizeof(":tt") - 1U);        // length without the terminator

        ret = stk_semihosting_call(SEMIHOSTING_SYS_OPEN, block);
        if (ret == -1)
            return -1;
        handle = ret;
    }

    block[0] = (const void *)(intptr_t)handle;
    block[1] = buf;
    block[2] = (const void *)nbyte;

    ret = stk_semihosting_call(SEMIHOSTING_SYS_WRITE, block); // returns the number of bytes NOT written
    if ((ret == -1) || (ret == (int)nbyte)) // SEGGER may return -1, a full miss is an error as well
        return -1;

    return (ssize_t)nbyte - (ssize_t)ret;

#endif
}

void stk_semihosting_put_hex(const char *label, uint32_t value)
{
    char text[9];
    for (int i = 0; i < 8; ++i)
        text[i] = "0123456789abcdef"[(value >> (28 - (4 * i))) & 0xFU];
    text[8] = '\0';

    stk_semihosting_puts(label, strlen(label));
    stk_semihosting_puts(text, strlen(label));
}

/*! \brief     Write a character to the host console.
    \param[in] c: Character.
*/
static inline void smh_writec(char c)
{
    stk_semihosting_call(SEMIHOSTING_SYS_WRITEC, &c);
}

/*! \brief  Read a character from the host console.
    \return Character.
*/
static inline int32_t smh_readc(void)
{
    return stk_semihosting_call(SEMIHOSTING_SYS_READC, NULL);
}

int _open(const char *path, int oflag, ...)
{
    (void)path;
    (void)oflag;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

int _close(int fildes)
{
    (void)fildes;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

ssize_t _read(int fildes, void* buf, size_t nbyte)
{
    (void)fildes;
    (void)buf;
    (void)nbyte;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

/*! \brief     Write to a file descriptor (C library backend of printf, puts, fwrite, ...).
    \note      Standard output and error (file descriptors 1 and 2) go to the host console, every other
                descriptor fails with ENOSYS. printf() of the C library formats through this function, which needs
                much less stack than formatting into a local buffer in the caller's (thread task) stack.
    \param[in] fildes: File descriptor.
    \param[in] buf:    Data.
    \param[in] nbyte:  Size of the data (bytes).
    \return    Number of bytes written or -1 on error.
*/
SEMIHOSTING_WEAK ssize_t _write(int fildes, const void* buf, size_t nbyte)
{
    if ((fildes == 1) || (fildes == 2))
    {
        const ssize_t n = stk_semihosting_puts((const char *)buf, nbyte);
        if (n < 0)
            errno = EIO;
        return n;
    }

    errno = ENOSYS;
    return -1;
}

off_t _lseek(int fildes, off_t offset, int whence)
{
    (void)fildes;
    (void)offset;
    (void)whence;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

SEMIHOSTING_WEAK int _fstat(int fildes, struct stat *buf)
{
    // stdin/stdout/stderr are character devices
    if ((fildes >= 0) && (fildes <= 2))
    {
        buf->st_mode = S_IFCHR;
        return 0;
    }

    errno = ENOSYS;
    return -1;
}

SEMIHOSTING_WEAK int _isatty(int fildes)
{
    // stdout/stderr are a terminal: the C library then line-buffers them, otherwise printf() output stays in
    // the buffer until it is full or fflush() is called and does not show up in the debugger console
    if ((fildes >= 0) && (fildes <= 2))
        return 1;

    errno = ENOSYS;
    return 0;
}

pid_t _getpid(void)
{
    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

int _kill(pid_t pid, int sig)
{
    (void)pid;
    (void)sig;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

int _gettimeofday(struct timeval *tv, void *tz)
{
    (void)tv;
    (void)tz;

    // TODO: not implemented
    SEMIHOSTING_UNIMPLEMENTED();
    return -1;
}

// note: printf() is intentionally not overridden: formatting into a local buffer increases the stack requirement
// of thread tasks, printf() of the C library works via _write (see above) which needs a lot less stack.
/*int printf(const char *fmt, ...)
{
    char buffer[SEMIHOSTING_PRINTF_BUFFER] = {};
    int32_t n;

    va_list va;
    va_start(va, fmt);
    n = vsnprintf(buffer, (sizeof(buffer) - 1U), fmt, va);
    va_end(va);

    if (n > 0)
    {
        // vsnprintf reports the untruncated length
        const size_t len = ((size_t)n < sizeof(buffer)) ? (size_t)n : (sizeof(buffer) - 1U);
        stk_semihosting_puts(buffer, len);
    }

    return n;
}*/

/*! \brief     Write a character to the host console.
    \param[in] c: Character.
    \return    Character written.
*/
int putchar(int c)
{
    smh_writec((char)c);
    return c;
}

/*! \brief  Read a character from the host console.
    \return Character.
*/
int getchar(void)
{
    return smh_readc();
}

/*! \brief     Get the time from the host.
    \param[out] _timer: Optional pointer to store the time to.
    \return    Time in seconds since the Epoch.
*/
time_t time(time_t *_timer)
{
    return stk_semihosting_call(SEMIHOSTING_SYS_TIME, _timer);
}
