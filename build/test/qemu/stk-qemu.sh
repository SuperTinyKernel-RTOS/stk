#!/usr/bin/env bash

PACKAGE=$1
ARCH=$2
CPU=$3
BOARD=$4
WORK_DIR=$5
KERNEL=$6

# Initialize FLAGS
FLAGS=""

# Set FLAGS depending on ARCH
case "${ARCH}" in
    "qemu-system-riscv32")
        # Use -device loader to handle the 0x20010000 entry point
        FLAGS="-semihosting -d unimp,guest_errors \
               -bios none -device loader,file=/fw/${KERNEL},cpu-num=0"
        KERNEL_ARG="" 
        ;;
    "qemu-system-gnuarmeclipse")
        # Standard ARM semihosting uses the -kernel flag
        FLAGS="-semihosting-config enable=on,target=native -d guest_errors"
        KERNEL_ARG="-kernel /fw/${KERNEL}"
        ;;
    *)
        echo "Unknown architecture: ${ARCH}"
        exit 1
        ;;
esac

# Run emulator (semihosting output goes to stderr)
LOG=$(mktemp)
docker run -v ${WORK_DIR}:/fw ${PACKAGE} ${ARCH} \
    -cpu ${CPU} -machine ${BOARD} -nographic ${FLAGS} \
    ${KERNEL_ARG} > /dev/null 2> "${LOG}" & PID=$!

# Wait until the test suite reports its result, QEMU exits, or the time limit is reached
TIMEOUT_SEC=60
SECONDS=0
while kill -0 ${PID} 2>/dev/null && [ ${SECONDS} -lt ${TIMEOUT_SEC} ]; do
    grep -q "STKTEST-RESULT:" "${LOG}" && break
    sleep 1
done

if ! grep -q "STKTEST-RESULT:" "${LOG}"; then
    echo "No test result within ${SECONDS}s (time limit ${TIMEOUT_SEC}s)"
fi

# Kill emulator
kill ${PID} &> /dev/null
wait ${PID} 2>/dev/null

cat "${LOG}"
rm -f "${LOG}"
