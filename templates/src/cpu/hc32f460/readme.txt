1) Code migration

hc32f460_ddl/        copied from hc32f460_ddl_Rev2.2.0 (keep identical)
startup_hc32f460.s   copied from hc32f460_ddl_Rev2.2.0/example/ev_hc32f460_lqfp100_v2/usart/uart_polling/EWARM
ddl_config.h         copied hc32f460_ddl_Rev2.2.0/example/ev_hc32f460_lqfp100_v2/usart/uart_polling/source
                     then turn on all DDL_XXX_ENABLE = DDL_ON
flashloader/         copied from hc32f460_ddl_Rev2.2.0/example/ev_hc32f460_lqfp100_v2/usart/uart_polling/EWARM
                     then modified accroding to ulp8 file path

关于IAR开发：
- 处理器选择 Cortex-M4
- Linker选择 ulp8自动生成的icf
- Debugger/Setup/Device description file 选择 hc32f460_ddl\mcu\EWARM\HDSC_HC32F460.svd(可以仿真了)
- Debugger/Download/Override default .board file
   ->flashloader/xxx.board  这个文件要按照文件路径自己修改下

2) include hierarchy
hc32f460_ddl/driver/src/hc32f460_adc.c
	|- hc32f460_ddl/driver/inc/hc32f460_adc.h
	    |- #include "hc32_common.h"
		|   |#if defined(HC32F460)
		|	|#include "hc32f460.h" //寄存器定义文件
		|	|#include "system_hc32f460.h"
		|	|#else
		|	|#error "Please select first the target HC32xxxx device used in your application (in hc32xxxx.h file)"
		|	|#endif
		|
        |- #include "ddl_config.h"

hc32f460_ddl_Rev2.2.0/example/ev_hc32f460_lqfp100_v2/usart/uart_polling/source/main.c
	|#include "hc32_ddl.h"  /////D:/git/ulp8/hc32f460/src/cpu/hc32f460/hc32f460_ddl/mcu/common
		|#include "hc32_common.h"
		|#include "ddl_config.h"
		|
		|#if defined (USE_DEVICE_DRIVER_LIB)   <-------
		|#if (DDL_ADC_ENABLE == DDL_ON) <---- //ddl_config.h
		|#include "hc32f460_adc.h"
		|#endif /* DDL_ADC_ENABLE */
		| ...

3) boot hierarchy graph when USE_HAL_DRIVER
startup_xxx.s ---- copied from ddl/example/uart/uart_dma/EWARM/
    |_ Reset_Handler
	    |_ SystemInit()          ---- //system_xxx.c
		|    |_ SystemCoreClockUpdate()
		|
	    |_ __iar_program_start
		     |_ __low_level_init ---- //system_xxx.c
			      |_ __iar_data_init3
				  |_ SystemInit();
				  |_ main()
				      |_ sys_init()
