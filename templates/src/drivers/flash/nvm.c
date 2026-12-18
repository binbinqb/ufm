/*
 * 	miaofng@2010 initial version
 *		This file is used to provide non-volatile data storage function
 *
 *	to avoid data lost in case of unwanted power down, principal:
 *		the other rom contains correct data before erase operation!!!
 *
 */

#include "ulp/config.h"
#include <stdlib.h>
#include <stddef.h>
#include "ulp/nvm.h"
#include "ulp/flash.h"

#define WITH_NVM_BAK 0
#define NVM_MAGIC (0x13572468)
#define NVM_ALIGN 8

char nvm_flag_null;

static int align(int value, int page_size)
{
	int left = value % page_size;
	value += (left != 0) ? page_size : 0;
	value -= left;
	return value;
}

int nvm_init(void)
{
	char *src, *dst, *bak;
	int sz_ram, sz_ram_aligned, pages;
	int32_t magic, sz_nvm;

#if __ICCARM__ == 1
	dst = __section_begin(".nvm.ram");
	sz_ram = (int)__section_end(".nvm.ram") - (int)__section_begin(".nvm.ram");
#endif
#if __CC_ARM == 1
	extern const int __NVM_RAM$$Base;
	extern const int __NVM_RAM$$Limit;
	dst = (char *) &__NVM_RAM$$Base;
	sz_ram = (char *) &__NVM_RAM$$Limit - dst;
#endif
	if(sz_ram == 0) { //no nvm var is used
		nvm_flag_null = 0;
		return 0;
	}

	sz_ram_aligned = align(sz_ram, NVM_ALIGN);
	pages = align(sz_ram_aligned + NVM_ALIGN, FLASH_PAGE_SZ) / FLASH_PAGE_SZ;
	src = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages); //rom 1
	bak = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages - pages); // rom 2

	//rom 1 -> ram, always read & erase rom 1 in case of "rom1 not null!!!"
	flash_Read(&magic, src, sizeof(magic));
	flash_Read(&sz_nvm, src + 4, sizeof(sz_nvm));

	if((magic == NVM_MAGIC) && (sz_nvm == sz_ram)) {
		flash_Read(dst, src + 8, sz_ram);

#if WITH_NVM_BAK == 1
		//rom1 data is ok, rom1 -> rom 2
		flash_Erase(bak, pages);
		flash_Write(bak + 4, &sz_nvm, 4);
		flash_Write(bak + 8, dst, sz_ram);
		flash_Write(bak + 0, &magic, 4);
		flash_Erase(src, pages); //erase rom 1
#endif
		nvm_flag_null = 0;
		return 0;
	}

#if WITH_NVM_BAK == 1
	//to avoid one more time erase op on an empty flash page
	if(sz_nvm != -1) {
		flash_Erase(src, pages); //erase rom 1
	}

	//rom 2 -> ram
	src = bak;
	flash_Read(&magic, src, 4);
	flash_Read(&sz_nvm, src + 4, 4);
	if((magic == NVM_MAGIC) && (sz_nvm == sz_ram)) {
		flash_Read(dst, src + 8, sz_ram);
		nvm_flag_null = 0;
		return 0;
	}
#endif

	//fail ...
	nvm_flag_null = 1;
	return -1;
}

int nvm_save(void)
{
	char *src, *dest;
	int32_t magic = NVM_MAGIC;
	int sz_ram, sz_ram_aligned, pages;

#if __ICCARM__ == 1
	src = __section_begin(".nvm.ram");
	sz_ram = (int)__section_end(".nvm.ram") - (int)__section_begin(".nvm.ram");
#endif
#if __CC_ARM == 1
	extern const int __NVM_RAM$$Base;
	extern const int __NVM_RAM$$Limit;
	src = (char *) &__NVM_RAM$$Base;
	sz_ram = (char *) &__NVM_RAM$$Limit - src;
#endif
	if(sz_ram == 0)
		return 0;
	sz_ram_aligned = align(sz_ram, NVM_ALIGN);
	pages = align(sz_ram_aligned + NVM_ALIGN, FLASH_PAGE_SZ) / FLASH_PAGE_SZ;
	dest = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages); //rom 1

	//ram -> rom 1
#if WITH_NVM_BAK == 1
#else
	//to avoid one more time erase op on an empty flash page
	int x;
	flash_Read(&x, dest, 4);
#if CONFIG_CPU_HC32L13X == 1
	/*NF: force to erase
	mcu will hangup() when unlock
	i do not know why :(
	*/
	x = 0;
#endif
	if(x != -1) {
		flash_Erase(dest, pages);
	}

#if 0
	flash_Write(dest + 4, &sz_ram, 4);
	flash_Write(dest + 8, src, sz_ram);
	flash_Write(dest + 0, &magic, 4);
#else
	//to support dword(64it) type flash like stm32l431
	int32_t magic_and_size[2];
	magic_and_size[0] = magic;
	magic_and_size[1] = sz_ram;
	flash_Write(dest + 0, magic_and_size, 8);
	flash_Write(dest + 8, src, sz_ram_aligned);
#endif

#endif

	//ram -> rom 2, erase rom 1
#if WITH_NVM_BAK == 1
	char *bak = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages - pages); // rom 2
	flash_Erase(bak, pages);
	flash_Write(bak + 4, &sz_ram, 4);
	flash_Write(bak + 8, src, sz_ram);
	flash_Write(bak + 0, &magic, 4);
	flash_Erase(dest, pages);
#endif

	nvm_flag_null = 0;
	return 0;
}

/*clear nvm strorage to default state*/
int nvm_clear(void)
{
	char *dest, *bak;
	int sz_ram, pages;

#if __ICCARM__ == 1
	//src = __section_begin(".nvm.ram");
	sz_ram = (int)__section_end(".nvm.ram") - (int)__section_begin(".nvm.ram");
#endif
#if __CC_ARM == 1
	extern const int __NVM_RAM$$Base;
	extern const int __NVM_RAM$$Limit;
	//src = (char *) &__NVM_RAM$$Base;
	sz_ram = (char *) &__NVM_RAM$$Limit - (char *) &__NVM_RAM$$Base;
#endif
	if(sz_ram == 0)
		return 0;

	sz_ram = align(sz_ram, NVM_ALIGN);
	pages = align(sz_ram + 8, FLASH_PAGE_SZ) / FLASH_PAGE_SZ;
	dest = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages); //rom 1

	//erase rom 2
#if WITH_NVM_BAK == 1
	bak = (char *)FLASH_ADDR(FLASH_PAGE_NR - pages - pages); // rom 2
	flash_Erase(bak, pages);
#endif

	//erase rom 1
	flash_Erase(dest, pages);
	nvm_flag_null = 1;
	return 0;
}

//for power-down auto save function
void nvm_isr(void)
{
	nvm_save();
}

int nvm_is_null(void)
{
	return nvm_flag_null;
}

#include "shell/cmd.h"
#include <string.h>
#include <intrinsics.h>

static int cmd_nvm_func(int argc, char *argv[])
{
	const char *usage = {
		"nvm save	.nvm.ram -> .nvm.rom\n"
		"nvm clear	.nvm.rom = 0xff\n"
	};

	if((argc == 2) && (!strncmp("save", argv[1], 2))) {
		nvm_save();
		printf("<+0, OK!\n");
		return 0;
	}

	if((argc == 2) && (!strncmp("clear", argv[1], 2))) {
		nvm_clear();
		printf("<+0, OK!\n");
		return 0;
	}

	printf("%s", usage);
	printf("nvm_is_null = %d\n", nvm_flag_null);
	return 0;
}

const cmd_t cmd_nvm = {"nvm", cmd_nvm_func, "nvm operation cmds"};
DECLARE_SHELL_CMD(cmd_nvm)
