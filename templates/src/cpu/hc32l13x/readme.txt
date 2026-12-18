1) files description
interrupts_xxx.c -- copied from ddl/mcu/common/
system_xxx.c   ---- copied from ddl/mcu/common/
ddl.c          ---- copied from ddl/driver/src/
ddl_device.c   ---- copied from ddl/example/uart/uart_dma/source/
startup_xxx.s  ---- copied from ddl/example/uart/uart_dma/EWARM/
xxx.icf        ---- copied from ddl/example/uart/uart_dma/EWARM/

2) ddl folder files description
ddl/driver  like ST's std-peri lib
ddl/mcu/common ---- like cmsis
ddl/mcu/EWARM  ---- debug scripts, move to projects/template-xxx folder already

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
