/* Binds the vectors of cortex-m-rt to the STK handlers (CMSIS names). Link with -Tstk-cortex-m-rt.x.
 * The names can not be remapped in stk_config.h: "SysTick" is also a CMSIS macro. */
EXTERN(SysTick_Handler PendSV_Handler SVC_Handler);
SysTick = SysTick_Handler;
PendSV = PendSV_Handler;
SVCall = SVC_Handler;
