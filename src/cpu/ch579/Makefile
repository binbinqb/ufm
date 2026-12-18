inc-y += ./

# def-y += HC32F460
# def-y += USE_DEVICE_DRIVER_LIB
# def-y += __DEBUG
# def-y += __FPU_PRESENT
# def-y += XTAL_VALUE=$(CONFIG_HSE_VALUE)
def-y += CLK32MSYS
#def-y += DEBUG

inc-y += ./
#obj-y += system_clk.o

#CMSIS
inc-y += EVT/SRC/CMSIS/Include/

#start-up
obj-y += EVT/SRC/Startup/startup_ARMCM0.o

#net
inc-$(CONFIG_CH579_NET) += EVT/NET/LIB/
obj-$(CONFIG_CH579_NET) += EVT/NET/LIB/CH57xNET.LIB
def-$(CONFIG_CH579_NET) += CH57xNET_MAX_SOCKET_NUM=$(CONFIG_CH57xNET_MAX_SOCKET_NUM)
def-$(CONFIG_CH579_NET) += RX_QUEUE_ENTRIES=$(CONFIG_RX_QUEUE_ENTRIES)

#StdPeriphDriver
inc-y += EVT/SRC/StdPeriphDriver/inc/
obj-y += EVT/SRC/StdPeriphDriver/CH57x_adc.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_clk.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_flash.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_gpio.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_int.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_lcd.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_pwm.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_pwr.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_spi0.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_spi1.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_sys.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_timer0.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_timer1.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_timer2.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_timer3.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_uart0.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_uart1.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_uart2.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_uart3.o
obj-y += EVT/SRC/StdPeriphDriver/CH57x_usbdev.o
#obj-y += EVT/SRC/StdPeriphDriver/CH57x_usbhostBase.o
#obj-y += EVT/SRC/StdPeriphDriver/CH57x_usbhostClass.o
