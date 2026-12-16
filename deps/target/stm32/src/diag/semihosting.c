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

#include "semihosting.h"

/*! \file  semihosting.c
    \brief Semihosting back-end of the C library (console output and input through the debugger).
    \note  Not implemented calls (marked "TO-DO") stop the CPU with STK_SEMIHOSTING_UNIMPLEMENTED() or return an error.
    \see   https://github.com/ARM-software/abi-aa/blob/main/semihosting/semihosting.rst
*/

#if !defined(STK_TRACE_SEMIHOSTING_DEBUG) && !defined(STK_TRACE_SEMIHOSTING)
    #define STK_TRACE_SEMIHOSTING_DEBUG
#endif

void stk_semihosting_exit(int code)
{
    // Semihosting 2.0 is not supported by older QEMU, use more portable STK_SEMIHOSTING_ReportException
    //const uintptr_t args[2] = { STK_SEMIHOSTING_APPLICATION_EXIT, (uintptr_t)code };
    //(void)stk_semihosting_call(STK_SEMIHOSTING_SYS_EXIT_EXTENDED, args);

    uintptr_t reason = (code == 0) ? STK_SEMIHOSTING_APPLICATION_EXIT : (uintptr_t)code;
    (void)stk_semihosting_call(STK_SEMIHOSTING_ReportException, (const void *)reason);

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
        stk_semihosting_call(STK_SEMIHOSTING_SYS_WRITE0, chunk);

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

        ret = stk_semihosting_call(STK_SEMIHOSTING_SYS_OPEN, block);
        if (ret == -1)
            return -1;
        handle = ret;
    }

    block[0] = (const void *)(intptr_t)handle;
    block[1] = buf;
    block[2] = (const void *)nbyte;

    ret = stk_semihosting_call(STK_SEMIHOSTING_SYS_WRITE, block); // returns the number of bytes NOT written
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
