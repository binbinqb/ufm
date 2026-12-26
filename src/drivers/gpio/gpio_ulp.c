/**
 * @file gpio_ulp.c
 * @brief Resolve board GPIO names and dispatch logical pin operations.
 * @par Original implementation
 * miaofng, 2016-09-12.
 */

#include "ulp/sys.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "ulp/gpio.h"
#include "gpio_pin.h"

#if CONFIG_LIB_SHELL == 1 && CONFIG_GPIO_CMD == 1
#include <ctype.h>
#include "shell/cmd.h"
#include "common/bitops.h"
#define NR_OF_GPIO (GPIO_TAIL - GPIO_HEAD)
static const char *gpio_mode_name_list[] = GPIO_MODE_LIST;
#endif

/* AC6 将板级引脚描述连续放入只读段，Limit 指向最后一项的下一位置。 */
#if defined(__ARMCC_VERSION)
extern const int __gpio$$Base;
extern const int __gpio$$Limit;
#define GPIO_HEAD ((gpio_t *)&__gpio$$Base)
#define GPIO_TAIL ((gpio_t *)&__gpio$$Limit)
#endif

static const gpio_drv_t *const gpio_drv_list[] = {
	&gpio_def,
#if CONFIG_GPIO_DUMMY == 1
	&gpio_dummy,
#endif
#if CONFIG_GPIO_MCP == 1
	&gpio_mcp,
#endif
#if CONFIG_GPIO_MBI == 1
	&gpio_mbi,
#endif
#if CONFIG_GPIO_HC595 == 1
	&gpio_hc595,
#endif
#if CONFIG_GPIO_PCA955X == 1
	&gpio_pca9555,
#endif
};

static const gpio_drv_t *gpio_driver_search(const char *bind);
static int gpio_cfg_hw(gpio_t *gpio);
static int gpio_set_hw(gpio_t *gpio, int high);
static int gpio_get_hw(gpio_t *gpio);

static gpio_t *name_search(const char *name)
{
	if (name == NULL || *name == '\0') {
		return NULL;
	}

	for (gpio_t *gpio = GPIO_HEAD; gpio < GPIO_TAIL; ++gpio) {
		if (strcmp(gpio->name, name) == 0) {
			return gpio;
		}
		if (gpio->alias != NULL && strcmp(gpio->alias, name) == 0) {
			return gpio;
		}
	}
	return NULL;
}

static const gpio_drv_t *gpio_driver_search(const char *bind)
{
	const gpio_drv_t *result = &gpio_def;
	int N = sizeof(gpio_drv_list) / sizeof(gpio_drv_t *);
	for(int i = 0; i < N; i ++) {
		const gpio_drv_t *driver = gpio_drv_list[i];
		int n = strlen(driver->name);
		if(!strncmp(driver->name, bind, n)) {
			result = driver;
			break;
		}
	}

	return result;
}

/* 整张表检查完再动硬件。每个端口用一个临时位图，启动完不占静态 RAM。 */
static int gpio_check_table(void)
{
	uint32_t used[GPIO_PORT_COUNT] = {0};

	if (GPIO_HEAD == GPIO_TAIL) {
		return GPIO_INIT_INVALID;
	}
	for (gpio_t *gpio = GPIO_HEAD; gpio < GPIO_TAIL; ++gpio) {
		if (gpio->bind == NULL || *gpio->bind == '\0') {
			return GPIO_INIT_INVALID;
		}
		if (gpio->name == NULL || *gpio->name == '\0') {
			return GPIO_INIT_INVALID;
		}
		/* 按名字只能找到第一项。找到的是前面的引脚，说明名字被占用。 */
		if (name_search(gpio->name) != gpio) {
			return GPIO_INIT_CONFLICT;
		}
		if (gpio->alias != NULL && name_search(gpio->alias) != gpio) {
			return GPIO_INIT_CONFLICT;
		}
		if (gpio_driver_search(gpio->bind) != &gpio_def) {
			continue;
		}
		unsigned port;
		unsigned pin;
		if (!gpio_parse_pin(gpio->bind, &port, &pin)) {
			return GPIO_INIT_INVALID;
		}
		uint32_t mask = 1U << pin;
		if ((used[port] & mask) != 0U) {
			return GPIO_INIT_CONFLICT;
		}
		used[port] |= mask;
	}
	return 0;
}

static int gpio_configure_pins(bool mcu)
{
	for (gpio_t *gpio = GPIO_HEAD; gpio < GPIO_TAIL; ++gpio) {
		bool on_mcu = gpio_driver_search(gpio->bind) == &gpio_def;
		if (on_mcu != mcu) {
			continue;
		}
		if (gpio_cfg_hw(gpio) != 0) {
			return GPIO_INIT_CONFIG;
		}
	}
	return 0;
}

int gpio_init(void)
{
	int result = gpio_check_table();
	if (result != 0) {
		return result;
	}

	/* 外扩芯片可能要用 MCU 的总线和片选，先把 MCU 引脚配好。 */
	if (gpio_def.init != NULL && gpio_def.init() != 0) {
		return GPIO_INIT_DRIVER;
	}
	result = gpio_configure_pins(true);
	if (result != 0) {
		return result;
	}

	size_t count = sizeof(gpio_drv_list) / sizeof(gpio_drv_list[0]);
	if (count == 1U) {
		return 0;
	}
	for (size_t i = 1; i < count; ++i) {
		const gpio_drv_t *driver = gpio_drv_list[i];
		if (driver->init != NULL && driver->init() != 0) {
			return GPIO_INIT_DRIVER;
		}
	}
	return gpio_configure_pins(false);
}

static int gpio_cfg_hw(gpio_t *gpio)
{
	int ecode = -1;
	const gpio_drv_t *driver = gpio_driver_search(gpio->bind);
	sys_verify(!driver->config(gpio));
	switch(gpio->mode) {
	case GPIO_PP0:
	case GPIO_OD0:
		sys_verify(!gpio_set_h((int) gpio, 0));
		break;
	case GPIO_PP1:
	case GPIO_OD1:
		sys_verify(!gpio_set_h((int) gpio, 1));
		break;
	default:
		break;
	}

	ecode = 0;
error:
	return ecode;
}

static inline int gpio_set_hw(gpio_t *gpio, int high)
{
	const gpio_drv_t *driver = gpio_driver_search(gpio->bind);
	return driver->set(gpio, high);
}

static inline int gpio_get_hw(gpio_t *gpio)
{
	const gpio_drv_t *driver = gpio_driver_search(gpio->bind);
	return driver->get(gpio);
}

int gpio_handle(const char *fmt, ...)
{
	char name[16];
	va_list args;

	if (fmt == NULL) {
		return GPIO_NONE;
	}
	va_start(args, fmt);
	int length = vsnprintf(name, sizeof(name), fmt, args);
	va_end(args);

	/* 名字被截断时不能继续查找，否则可能操作同前缀的另一个引脚。 */
	if (length < 0 || (size_t)length >= sizeof(name)) {
		return GPIO_NONE;
	}
	return (int)name_search(name);
}

int gpio_cfg_h(int handle)
{
	if (handle == GPIO_NONE) {
		return -1;
	}
	return gpio_cfg_hw((gpio_t *)handle);
}

int gpio_set_h(int handle, int yes)
{
	if (handle == GPIO_NONE) {
		return -1;
	}

	gpio_t *gpio = (gpio_t *)handle;
	if (gpio->on_set != NULL) {
		int result = gpio->on_set(handle, yes);
		if (result == GPIO_OVER) {
			return 0;
		}
		if (result != 0) {
			return result;
		}
	}

	int high = (yes != 0) ^ gpio->invt;
	int result = gpio_set_hw(gpio, high);
	if (result == GPIO_OVER) {
		return 0;
	}
	return result;
}

int gpio_read_checked(gpio_t *gpio)
{
	if (!gpio)
		return -1;
	int high = gpio_get_hw(gpio);
	if (high < 0)
		return high;
	return (high != 0) ^ gpio->invt;
}

int gpio_get_h(int handle)
{
	if (handle == GPIO_NONE)
		return -1;
	gpio_t *gpio = (gpio_t *)handle;
	/* Preserve the historical boolean contract for unmigrated products. */
	return (gpio_get_hw(gpio) != 0) ^ gpio->invt;
}

int gpio_inv_h(int handle)
{
	if (handle == GPIO_NONE) {
		return -1;
	}
	gpio_t *gpio = (gpio_t *)handle;
	if (!gpio->on_set && gpio_driver_search(gpio->bind) == &gpio_def) {
		return gpio_def.inv(gpio);
	}
	int yes = gpio_read_checked((gpio_t *)handle);
	if (yes < 0)
		return yes;
	return gpio_set_h(handle, !yes);
}

//////////////////////gpio_xxx/////////////////////////////
int gpio_cfg(const char *name)
{
	return gpio_cfg_h((int)name_search(name));
}

int gpio_set(const char *name, int high)
{
	return gpio_set_h((int)name_search(name), high);
}

int gpio_get(const char *name)
{
	return gpio_get_h((int)name_search(name));
}

int gpio_inv(const char *name)
{
	return gpio_inv_h((int)name_search(name));
}

#if CONFIG_LIB_SHELL == 1 && CONFIG_GPIO_CMD == 1
static int mode_search(const char *mode_name)
{
	int mode = in_list_str(
		mode_name,
		gpio_mode_name_list,
		sizeof(gpio_mode_name_list) / sizeof(gpio_mode_name_list[0])
	);

	return mode;
}

int gpio_cfg_mode(const char *name, const char *mode_name)
{
	int ecode = -1;
	struct gpio_s gpiox;

	if (mode_name == NULL) {
		return -1;
	}
	gpio_t *gpiox_rom = name_search(name);
	int mode = mode_search(mode_name);
	sys_verify(gpiox_rom != NULL);
	sys_verify(mode != NOT_IN_LIST);

	memcpy(&gpiox, gpiox_rom, sizeof(gpio_t));
	gpiox.mode = (gpio_mode_t)mode;
	ecode = gpio_cfg_h((int) &gpiox);

error:
	return ecode;
}

//1 ->   true
//0 ->   false
static int IsMatch(const char* reg, const char *str) {
	int r_len = (int)strlen(reg);
	int r_p = 0;
	int r_p_last = -1;
	int s_len = (int)strlen(str);
	int s_p = 0;
	int s_p_last = -1;

	while (s_p < s_len) {
		if (r_p < r_len && (*(str + s_p) == *(reg + r_p))) {
			r_p++;
			s_p++;
		}
		else if (r_p < r_len && (*(reg + r_p) == '*')) {
			r_p_last = r_p;
			r_p++;
			s_p_last = s_p;
		}
		else if (r_p_last > -1) {
			r_p = r_p_last + 1;
			s_p_last++;
			s_p = s_p_last;
		}
		else {
			return 0;//false
		}
	}
	while (r_p < r_len && (*(reg + r_p) == '*')) {
		r_p++;
	}
	if (r_p == r_len) {
		return 1;//true
	}

	return 0;//false
}

int gpio_set_multi(const char *filter, int high)
{
	int ecode = -1;
	int nr_matched = 0;

	gpio_t *gpio = GPIO_HEAD;
	for (; gpio < GPIO_TAIL; ++gpio) {
		int matched = 1;
		if(filter != NULL) {
			matched = IsMatch(filter, gpio->name) ? 1 : 0;
			if(gpio->alias) {
				matched = IsMatch(filter, gpio->alias) ? 1 : matched;
			}
		}

		if(matched) {
			nr_matched ++;
			sys_verify(!gpio_set_h((int) gpio, high));
		}
	}

	if(nr_matched > 0)
		ecode = 0;
error:
	return ecode;
}

int gpio_exist(const char *filter)
{
	int nr_matched = 0;

	gpio_t *gpio = GPIO_HEAD;
	for (; gpio < GPIO_TAIL; ++gpio) {
		int matched = IsMatch(filter, gpio->name) ? 1 : 0;
		if(gpio->alias) {
			matched = IsMatch(filter, gpio->alias) ? 1 : matched;
		}
		nr_matched += matched ? 1 : 0;
	}

	return nr_matched;
}

#define gpio_print_level(gpio, lvl) do { \
	if(gpio->alias) printf("<%+d, %s(/%s)\n", lvl, gpio->name, gpio->alias); \
	else printf("<%+d, %s\n", lvl, gpio->name); \
} while(0)

int gpio_get_multi(const char *filter)
{
	int ecode = -1;
	int nr_matched = 0;

	gpio_t *gpio = GPIO_HEAD;
	for (; gpio < GPIO_TAIL; ++gpio) {
		int matched_name  = 0;
		int matched_alias = 0;
		if(filter != NULL) {
			matched_name = IsMatch(filter, gpio->name);
			if(gpio->alias) {
				matched_alias = IsMatch(filter, gpio->alias);
			}
		}

		if(matched_name || matched_alias) {
			nr_matched ++;
			int level = gpio_get_h((int) gpio);
			gpio_print_level(gpio, level);
		}
	}

	if(nr_matched > 0)
		ecode = 0;
	return ecode;
}

void gpio_dump(int hgpio)
{
	gpio_t *gpio = (gpio_t *) hgpio;
	if(hgpio == GPIO_NONE) {
		printf("NONE");
		return;
	}

	const char *mode = "???";
	if((gpio->mode >= 0) && (gpio->mode < GPIO_NR_OF_MODE)) {
		mode = gpio_mode_name_list[gpio->mode];
	}

	const char *invt = (gpio->invt) ? "-" : "+";
	if(gpio->alias == NULL) {
		if(gpio->afx == 0) printf("%9s, %s%s => %s", mode, invt, gpio->bind, gpio->name);
		else printf("%4s@AF%02d, %s%s => %s", mode, gpio->afx, invt, gpio->bind, gpio->name);
	}
	else {
		if(gpio->afx == 0) printf("%9s, %s%s => %s(/%s)", mode, invt, gpio->bind, gpio->name, gpio->alias);
		else printf("%4s@AF%02d, %s%s => %s(/%s)", mode, gpio->afx, invt, gpio->bind, gpio->name, gpio->alias);
	}
}

static void gpio_dumps(const char *filter)
{
	gpio_t *gpio = GPIO_HEAD;
	int matched_count = 0;
	for (; gpio < GPIO_TAIL; ++gpio) {
		int matched = 1;
		if(filter != NULL) {
			matched = IsMatch(filter, gpio->name) ? 1 : 0;
			matched = (gpio->alias && IsMatch(filter, gpio->alias)) ? 1 : matched;
			matched = IsMatch(filter, gpio->bind) ? 1 : matched;
		}

		if(matched) {
			printf("%02d: ", matched_count ++);
			gpio_dump((int) gpio);
			printf("\n");
		}
	}
}

static char *trim(char *str)
{
	char *p = str;
	char *p1;
	if(p) {
		p1 = p + strlen(str) - 1;
		while(*p && isspace(*p)) p++;
		while(p1 > p && isspace(*p1)) *p1-- = '\0';
	}
	return p;
}

#if CONFIG_CMD_PATTERN == 1
static int gpio_wimg(const void *pattern, int bits, uint32_t image)
{
	int ecode = -1;
	int ofs = 0;

	gpio_t *gpio = GPIO_HEAD;
	for(int i = 0; gpio < GPIO_TAIL; gpio ++, i ++) {
		if(bit_get(i, pattern)) {
			int yes = bit_get(ofs ++, &image);
			sys_verify(!gpio_set_h((int) gpio, yes));
			sys_verify(ofs < 32);
		}
	}

	ecode = 0;
error:
	return ecode;
}

static int gpio_rimg(const void *pattern, int bits, uint32_t *pimage)
{
	int ecode = -1;
	int ofs = 0;
	*pimage = 0;

	gpio_t *gpio = GPIO_HEAD;
	for(int i = 0; gpio < GPIO_TAIL; gpio ++, i ++) {
		if(bit_get(i, pattern)) {
			int yes = gpio_get_h((int) gpio);
			if(yes) bit_set(ofs ++, pimage);
			else bit_clr(ofs ++, pimage);
			sys_verify(ofs < 32);
		}
	}

	ecode = 0;
error:
	return ecode;
}

#endif

static int cmd_gpio_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"GPIO USB0_VCC_EN=0\n"
		"GPIO USB0_VCC_EN=0 USB1_VPM_EN=1\n"
		"GPIO LIST [*]\n"
		"GPIO INVT XXX YYYY ...\n"
#if CONFIG_CMD_PATTERN == 1
		"GPIO WIMG 0-1,2 0x05    set gpio image specified in pattern\n"
		"GPIO RIMG 0-1,2         get gpio image specified in pattern\n"
#endif
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_LIST,
		CMD_INVT,
		CMD_WIMG,
		CMD_RIMG,
	};

	const char *cmd_list[] = {"LIST", "INVT", "WIMG", "RIMG"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_LIST:
		if(argc > 2) gpio_dumps(argv[2]);
		else gpio_dumps(NULL);
		return 0;

	case CMD_INVT:
		sys_verify(argc > 2);
		emsg = CMD_ERR_EXEC;
		for(int i = 2; i < argc; i ++) {
			sys_verify(!gpio_inv(argv[i]));
		}
		break;

#if CONFIG_CMD_PATTERN == 1
	case CMD_WIMG:
		{
			int image = 0;
			uint8_t pattern[16];
			memset(pattern, 0x00, sizeof(pattern));

			sys_verify(argc >= 4);
			sys_verify(!cmd_pattern_get_ex(argv[2], pattern, NR_OF_GPIO));
			sys_verify(!xtoi(argv[3], &image));
			emsg = CMD_ERR_EXEC;
			sys_verify(NR_OF_GPIO <= (sizeof(pattern) << 3));
			sys_verify(!gpio_wimg(pattern, NR_OF_GPIO, image));
		}
		break;

	case CMD_RIMG:
		{
			uint32_t image = 0;
			uint8_t pattern[16];
			memset(pattern, 0x00, sizeof(pattern));

			sys_verify(argc >= 3);
			sys_verify(!cmd_pattern_get_ex(argv[2], pattern, NR_OF_GPIO));
			emsg = CMD_ERR_EXEC;
			sys_verify(NR_OF_GPIO <= (sizeof(pattern) << 3));
			sys_verify(!gpio_rimg(pattern, NR_OF_GPIO, &image));
			printf("<+0, 0x%08X\n", image);
			return 0;
		}
		break;
#endif

	default:
		{
			int has_read = 0;
			emsg = CMD_ERR_PARA;
			for(int i = 1; i < argc; i ++) {
				char *p = strchr(argv[i], '=');
				if(p != NULL) { //write
					*p = '\0';
					{
						char *s_pin = argv[i];
						char *s_yes = p + 1;
						if(s_pin) s_pin = trim(s_pin);
						if(s_yes) s_yes = trim(s_yes);

						int yes;
						sys_verify(!xtoi(s_yes, &yes));
						sys_verify(gpio_exist(s_pin));
						emsg = CMD_ERR_CNDS;
						sys_verify(!gpio_set_multi(s_pin, yes));
						emsg = CMD_ERR_PARA;
					}

					/*restore to avoid bug when "GPIO XX=1 &1000"
					                                    ^         */
					*p = '=';
				}
				else { //read, only support 1
					char *pname = trim(argv[i]);
					int handle = (int)name_search(pname);
					if(handle != GPIO_NONE) {
						int level = gpio_get_h(handle);
						gpio_t *gpio = (gpio_t *) handle;
						gpio_print_level(gpio, level);
					}
					else {
						emsg = CMD_ERR_PARA;
						sys_verify(strchr(pname, '*') != NULL);
						sys_verify(!gpio_get_multi(pname));
					}
					has_read = 1;
				}
			}

			if(has_read) return 0;
		}
		break;
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
	return 0;
}

DECLARE_CMD(cmd_gpio) = {"GPIO", cmd_gpio_func, "gpio setting commands"};
#endif
