MEMORY
{
  FLASH : ORIGIN = 0x00000000, LENGTH = 4M
  RAM   : ORIGIN = 0x20000000, LENGTH = 4M
}

/* STK MPU sections (feature mpu of the stk crate) */
INCLUDE stk-mpu.x
