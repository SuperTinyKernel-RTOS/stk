/* Arm MPS2-AN521 (two Cortex-M33 cores), secure aliases: the cores run in the secure state */
MEMORY
{
  FLASH : ORIGIN = 0x10000000, LENGTH = 4M
  RAM   : ORIGIN = 0x38000000, LENGTH = 4M
}
