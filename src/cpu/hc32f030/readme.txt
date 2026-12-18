1) folders description
HC32F030_DDL_Rev1.3.1/driver  like ST's std-peri lib
HC32F030_DDL_Rev1.3.1/mcu/common ---- like cmsis
HC32F030_DDL_Rev1.3.1/mcu/EWARM  ---- debug scripts, move to template folder
- HC32F030.svd                   ---- device decription file
- HC32F030.board                 ---- flash loader
    |_ FlashHC32F030.flash
           |_ FlashHC32F030.out  ---- firmware
		   |_ FlashHC32F030.mac

2) boot hierarchy graph when USE_HAL_DRIVER
startup_hc32f030.s
    |_ Reset_Handler
	    |_ SystemInit()          ---- //system_hc32f030.c
		|    |_ SystemCoreClockUpdate()
		|
	    |_ __iar_program_start
		     |_ __low_level_init ---- //system_hc32f030.c
			      |_ __iar_data_init3
				  |_ SystemInit();
				  |_ main()
				      |_ sys_init()
