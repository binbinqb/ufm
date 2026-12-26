ifeq ($(CONFIG_DRIVER_LCD),y)
	obj-y += lcd.o
	ifeq ($(CONFIG_LIB_SHELL),y)
		obj-$(CONFIG_LCD_CMD) += lcd_cmd.o
	endif

	obj-$(CONFIG_OLED_SSD1306) += ssd1306.o
	obj-$(CONFIG_OLED_SH1106) += ssd1306.o
	obj-$(CONFIG_LCD_ST7735S) += st7735s.o
endif
