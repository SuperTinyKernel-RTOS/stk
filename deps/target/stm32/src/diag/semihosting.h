/*
 * SuperTinyKernel(TM) RTOS: Lightweight High-Performance Deterministic C++ RTOS for Embedded Systems.
 *
 * Source: https://github.com/SuperTinyKernel-RTOS
 *
 * Copyright (c) 2022-2026 Neutron Code Limited <stk@neutroncode.com>. All Rights Reserved.
 * License: MIT License, see LICENSE for a full text.
 */

#ifndef STK_STM32FX_SEMIHOSTING_H_
#define STK_STM32FX_SEMIHOSTING_H_

/*! \file  semihosting.h
    \brief ARM semihosting call (Cortex-M): requests to the debugger through the \c BKPT instruction.
    \see   https://github.com/ARM-software/abi-aa/blob/main/semihosting/semihosting.rst
*/

// =============================================================================
// SEMIHOSTING TRANSPORT & EXIT CONSTANTS
// =============================================================================

/*! \def   STK_SEMIHOSTING_BKPT_NUMBER
    \brief Immediate of the \c BKPT instruction which stands for a semihosting call.
*/
#define STK_SEMIHOSTING_BKPT_NUMBER         (0xAB)     //!< Software breakpoint immediate value for semihosting calls.
#define STK_SEMIHOSTING_APPLICATION_EXIT    (0x20026U) //!< Reason code for \c ADP_Stopped_ApplicationExit on target exit.

// =============================================================================
// SEMIHOSTING OPERATIONS (SYS_*)
// =============================================================================

#define STK_SEMIHOSTING_SYS_OPEN            (0x01) //!< Open a file, R1 -> {name, mode, name length}.
#define STK_SEMIHOSTING_SYS_CLOSE           (0x02) //!< Close a file, R1 -> {handle}.
#define STK_SEMIHOSTING_SYS_WRITEC          (0x03) //!< Write a character, R1 -> character.
#define STK_SEMIHOSTING_SYS_WRITE0          (0x04) //!< Write a null-terminated string, R1 -> string.
#define STK_SEMIHOSTING_SYS_WRITE           (0x05) //!< Write to a file, R1 -> {handle, data, length}, returns number of bytes NOT written.
#define STK_SEMIHOSTING_SYS_READ            (0x06) //!< Read from a file, R1 -> {handle, buffer, length}, returns number of bytes NOT read.
#define STK_SEMIHOSTING_SYS_READC           (0x07) //!< Read a character from the debug console, returns byte in R0.
#define STK_SEMIHOSTING_SYS_ISERROR         (0x08) //!< Check whether a status/return code in R1 is an error.
#define STK_SEMIHOSTING_SYS_ISTTY           (0x09) //!< Check whether a file handle in R1 is connected to an interactive stream/TTY.
#define STK_SEMIHOSTING_SYS_SEEK            (0x0A) //!< Seek to a byte offset in a file, R1 -> {handle, position}.
#define STK_SEMIHOSTING_SYS_FLEN            (0x0C) //!< Get the length of an open file, R1 -> {handle}.
#define STK_SEMIHOSTING_SYS_TMPNAM          (0x0D) //!< Generate a temporary filename, R1 -> {buffer, identifier, length}.
#define STK_SEMIHOSTING_SYS_REMOVE          (0x0E) //!< Delete a file on the host, R1 -> {name, name length}.
#define STK_SEMIHOSTING_SYS_RENAME          (0x0F) //!< Rename a file on the host, R1 -> {old_name, old_len, new_name, new_len}.
#define STK_SEMIHOSTING_SYS_CLOCK           (0x10) //!< Get target CPU ticks/centiseconds since execution started.
#define STK_SEMIHOSTING_SYS_TIME            (0x11) //!< Get current host time in seconds since the Unix epoch.
#define STK_SEMIHOSTING_SYS_SYSTEM          (0x12) //!< Execute a command string on the host shell, R1 -> {command, length}.
#define STK_SEMIHOSTING_SYS_ERRNO           (0x13) //!< Get the host C library \c errno value from the last semihosting call.
#define STK_SEMIHOSTING_SYS_GET_CMDLINE     (0x15) //!< Retrieve command-line arguments, R1 -> {buffer, size}.
#define STK_SEMIHOSTING_SYS_HEAPINFO        (0x16) //!< Query target heap and stack limit block, R1 -> {heap_info_ptr}.
#define STK_SEMIHOSTING_SYS_EXIT_EXTENDED   (0x20) //!< Exit execution with extended status/subcode, R1 -> {reason, subcode}.
#define STK_SEMIHOSTING_SYS_ELAPSED         (0x30) //!< Get 64-bit elapsed tick count, R1 -> {buffer_ptr}.
#define STK_SEMIHOSTING_SYS_TICKFREQ        (0x31) //!< Get the tick frequency (Hz) used by \c STK_SEMIHOSTING_SYS_ELAPSED.

// =============================================================================
// LEGACY / ALTERNATIVE SEMIHOSTING CALLS
// =============================================================================

#define STK_SEMIHOSTING_EnterSVC            (0x17) //!< Legacy/alternative call to enter SVC mode or notify debugger.
#define STK_SEMIHOSTING_ReportException     (0x18) //!< Report an exception or exit reason code, R1 -> reason/exception code.

/*! \def   STK_SEMIHOSTING_UNIMPLEMENTED
    \brief Stops the CPU (idle state) in a call which is not implemented yet.
*/
#define STK_SEMIHOSTING_UNIMPLEMENTED() do { __asm volatile("wfi"); } while(1)

/*! \def   STK_SEMIHOSTING_PRINTF_BUFFER
    \brief printf() buffer size (bytes).
    \note  Longer output is truncated.
*/
#define STK_SEMIHOSTING_PRINTF_BUFFER (128)

/*! \brief     Call the host (debugger).
    \param[in] reason: Operation, see STK_SEMIHOSTING_SYS_xxx.
    \param[in] arg:    Operation specific parameter.
    \return    Result of the operation (R0).
    \note      Without a debugger the BKPT ends up in the HardFault handler (see exceptions.c).
*/
static inline __attribute__((always_inline)) int stk_semihosting_call(int reason, const void *arg)
{
    register int r0 __asm("r0") = reason;
    register const void *r1 __asm("r1") = arg;

    __asm volatile ("bkpt %[imm]"
                    : "+r" (r0)
                    : "r" (r1), [imm] "i" (STK_SEMIHOSTING_BKPT_NUMBER)
                    : "r2", "r3", "ip", "lr", "memory", "cc");
    return r0;
}

/*! \brief     Write a zero terminated string to the host console.
*/
ssize_t stk_semihosting_puts(const char *str, size_t nbyte);

/*! \brief     Write a label followed by a 32-bit hexadecimal value to the host console.
*/
void stk_semihosting_put_hex(const char *label, uint32_t value);

/*! \brief     Terminate the program with the given exit code.
*/
__attribute__((noreturn)) void stk_semihosting_exit(int code);

#endif /* STK_STM32FX_SEMIHOSTING_H_ */
