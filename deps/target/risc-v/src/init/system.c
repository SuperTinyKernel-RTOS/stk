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
#include <errno.h>
#include <sys/types.h>

#include <risc-v/encoding.h>

#include "stk_system.h"
#include "stk_semihosting.h"

/*! \file  system.c
    \brief Minimal system calls of the STK RISC-V target (newlib/libnosys stubs): abort, assert and sbrk.
    \see   stk.ld (\c __heap_start, \c __heap_end)
*/

/*! \brief Abort the program: busy loop with the CPU in idle state. */
void abort(void) __attribute__((noreturn));

/*! \brief     Assertion failure handler of the C library: prints the reason and aborts.
    \param[in] file: Source file name.
    \param[in] line: Source line.
    \param[in] func: Function name.
    \param[in] expr: Failed expression.
*/
extern void __assert_func(const char *file, int line, const char *func, const char *expr) __attribute__((noreturn));

/*! \brief     Allocate memory from the heap (C library backend of malloc).
    \param[in] incr: Number of bytes to add to the heap, rounded up to the size of \c size_t.
    \return    Previous end of the heap on success, \c (caddr_t)-1 with \c errno set to \c ENOMEM if the
                heap, which is limited by \c __heap_end of the linker script, is exhausted.
*/
extern caddr_t _sbrk(int incr) __attribute__ ((used));

/*! \brief Restart the program, the default of __reset_hardware().
    \note  RISC-V has no standard system reset: interrupts of the calling hart are disabled and it jumps to the
           reset entry (\c _enter). Peripherals and other harts are not reset. Weak, override it with the reset of
           the device (e.g. a watchdog) if a hardware reset is required.
*/
void __reset_hardware(void) __attribute__ ((weak, noreturn));

void __reset_hardware(void)
{
    extern void _enter(void);

    clear_csr(mstatus, MSTATUS_MIE);
    write_csr(mie, 0);
    _enter();

    for (;;) {}
}

/*! \brief     End the program: a release build with \c STK_SYSTEMRESET_ON_EXIT calls __reset_hardware(), otherwise the
               exit code goes to the debugger or emulator through semihosting.
    \param[in] code: Exit code.
*/
void _exit(int code)
{
#if !defined(DEBUG) && defined(STK_SYSTEMRESET_ON_EXIT)
    (void)code;
    __reset_hardware();
#else
    stk_semihosting_exit(code);
#endif
}

void abort(void) __attribute__ ((weak, used, noreturn));

void abort(void)
{
    printf("abort(), exiting...");
    _exit(1);
}

void __assert_func(const char *file, int line, const char *func, const char *expr)
{
    printf("assert failed:\n - file: %s\n - line: %d\n - function: %s\n - what: %s\n", file, line, func, expr);
    abort();
}

caddr_t _sbrk(int incr)
{
    extern char __heap_start;
    extern char __heap_end;

    static char *heap_pos = &__heap_start;

    char *ret = heap_pos;
    const char *end = &__heap_end;

    // align the increment
    incr = (incr + (sizeof(size_t) - 1)) & (~(sizeof(size_t) - 1));

    if ((heap_pos + incr) > end)
    {
        errno = ENOMEM;
        return (caddr_t)-1;
    }

    heap_pos += incr;
    return (caddr_t)ret;
}
