/*
 * miaofng@2017-06-10 initial version
 */

#ifndef __GPIO_H_
#define __GPIO_H_

#include <stdint.h>
#include "ulp/config.h"

/*gpio mode list*/
typedef enum {
	/*input*/
	GPIO_AIN, //adc input
	GPIO_DIN,
	//GPIO_QIN, //DIN + IRQ

	GPIO_IPD, //pull down
	GPIO_QPD, //IPD + IRQ
	GPIO_QP1, //QPD + H LVL TRIG

	GPIO_IPU, //pull up
	GPIO_QPU, //IPU + IRQ
	GPIO_QP0, //QPU + L LVL TRIG

	/*output*/
	GPIO_PP0, //pp & init out 0
	GPIO_PP1, //pp & init out 1
	GPIO_OD0, //od & init out 0, 0->low level
	GPIO_OD1, //od & init out 1, 1->open drain(high level when pulled-up)

	GPIO_AFIN,
	GPIO_AFPP,
	GPIO_AFOD,

	GPIO_AOUT,
	GPIO_NR_OF_MODE,
} gpio_mode_t;

#define IS_GPI(mode) (mode <  GPIO_PP0)
#define IS_GPO(mode) (mode >= GPIO_PP0)

#define GPIO_MODE_LIST {\
	"AIN", \
	"DIN", \
	\
	"IPD", \
	"QPD", \
	"QP1", \
	\
	"IPU", \
	"QPU", \
	"QP0", \
	\
	"PP0", \
	"PP1", \
	"OD0", \
	"OD1", \
	\
	"AFIN", \
	"AFPP", \
	"AFOD", \
	"AOUT" \
}

typedef const struct gpio_s {
	const char *name; //"LED_RED"
	const char *bind; //"PA0" or "PB10" or "mcp0:PA0"
	gpio_mode_t mode;
	uint8_t afx : 6; //AF0..7,8..15,15-63@HC32F460
	uint8_t invt : 1; //inverted polar
	const char *alias;

	#define GPIO_ECND 0xFF01
	#define GPIO_OVER 0xAA00 //no needs to do any more operation
	int (*on_set)(int gpio, int yes);
} gpio_t;

#if defined(__ARMCC_VERSION)
#define __GPIO __attribute__((used, section("__gpio")))
#endif

#define GPIO_DECLARE(gpio_mode, gpio_bind, gpio_name) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 0, .afx = 0, .alias = NULL, .on_set = NULL};
#define GPIO_DECLARE_INV(gpio_mode, gpio_bind, gpio_name) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 1, .afx = 0, .alias = NULL, .on_set = NULL};

#define GPIO_DECLARE_WITH_ALIAS(gpio_mode, gpio_bind, gpio_name, gpio_alias) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 0, .afx = 0, .alias = #gpio_alias, .on_set = NULL};
#define GPIO_DECLARE_INV_WITH_ALIAS(gpio_mode, gpio_bind, gpio_name, gpio_alias) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 1, .afx = 0, .alias = #gpio_alias, .on_set = NULL};

#define GPIO_DECLARE_WITH_CB(gpio_mode, gpio_bind, gpio_name, gpio_on_set) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 0, .afx = 0, .alias = NULL, .on_set = gpio_on_set};
#define GPIO_DECLARE_INV_WITH_CB(gpio_mode, gpio_bind, gpio_name, gpio_on_set) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 1, .afx = 0, .alias = NULL, .on_set = gpio_on_set};

#define GPIO_DECLARE_EX(gpio_mode, gpio_bind, gpio_name, gpio_alias, gpio_on_set) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 0, .afx = 0, .alias = #gpio_alias, .on_set = gpio_on_set};
#define GPIO_DECLARE_INV_EX(gpio_mode, gpio_bind, gpio_name, gpio_alias, gpio_on_set) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 1, .afx = 0, .alias = #gpio_alias, .on_set = gpio_on_set};

#define GPIO_DECLARE_AFX(gpio_mode, gpio_bind, gpio_name, gpio_afx) \
	const gpio_t gpio_##gpio_name __GPIO = {.name = #gpio_name, .bind = #gpio_bind, .mode = gpio_mode, .invt = 0, .afx = gpio_afx, .alias = NULL, .on_set = NULL};

#define GPIO_DECLARE_AF0(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 0)
#define GPIO_DECLARE_AF1(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 1)
#define GPIO_DECLARE_AF2(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 2)
#define GPIO_DECLARE_AF3(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 3)
#define GPIO_DECLARE_AF4(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 4)
#define GPIO_DECLARE_AF5(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 5)
#define GPIO_DECLARE_AF6(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 6)
#define GPIO_DECLARE_AF7(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 7)

#define GPIO_DECLARE_AF8(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 8)
#define GPIO_DECLARE_AF9(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 9)
#define GPIO_DECLARE_AF10(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 10)
#define GPIO_DECLARE_AF11(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 11)
#define GPIO_DECLARE_AF12(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 12)
#define GPIO_DECLARE_AF13(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 13)
#define GPIO_DECLARE_AF14(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 14)
#define GPIO_DECLARE_AF15(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 15)

#define GPIO_DECLARE_AF16(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 16)
#define GPIO_DECLARE_AF17(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 17)
#define GPIO_DECLARE_AF18(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 18)
#define GPIO_DECLARE_AF19(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 19)
#define GPIO_DECLARE_AF20(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 20)
#define GPIO_DECLARE_AF21(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 21)
#define GPIO_DECLARE_AF22(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 22)
#define GPIO_DECLARE_AF23(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 23)
#define GPIO_DECLARE_AF24(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 24)
#define GPIO_DECLARE_AF25(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 25)
#define GPIO_DECLARE_AF26(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 26)
#define GPIO_DECLARE_AF27(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 27)
#define GPIO_DECLARE_AF28(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 28)
#define GPIO_DECLARE_AF29(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 29)
#define GPIO_DECLARE_AF30(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 30)
#define GPIO_DECLARE_AF31(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 31)
#define GPIO_DECLARE_AF32(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 32)
#define GPIO_DECLARE_AF33(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 33)
#define GPIO_DECLARE_AF34(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 34)
#define GPIO_DECLARE_AF35(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 35)
#define GPIO_DECLARE_AF36(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 36)
#define GPIO_DECLARE_AF37(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 37)
#define GPIO_DECLARE_AF38(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 38)
#define GPIO_DECLARE_AF39(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 39)
#define GPIO_DECLARE_AF40(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 40)
#define GPIO_DECLARE_AF41(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 41)
#define GPIO_DECLARE_AF42(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 42)
#define GPIO_DECLARE_AF43(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 43)
#define GPIO_DECLARE_AF44(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 44)
#define GPIO_DECLARE_AF45(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 45)
#define GPIO_DECLARE_AF46(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 46)
#define GPIO_DECLARE_AF47(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 47)
#define GPIO_DECLARE_AF48(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 48)
#define GPIO_DECLARE_AF49(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 49)
#define GPIO_DECLARE_AF50(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 50)
#define GPIO_DECLARE_AF51(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 51)
#define GPIO_DECLARE_AF52(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 52)
#define GPIO_DECLARE_AF53(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 53)
#define GPIO_DECLARE_AF54(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 54)
#define GPIO_DECLARE_AF55(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 55)
#define GPIO_DECLARE_AF56(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 56)
#define GPIO_DECLARE_AF57(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 57)
#define GPIO_DECLARE_AF58(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 58)
#define GPIO_DECLARE_AF59(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 59)
#define GPIO_DECLARE_AF60(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 60)
#define GPIO_DECLARE_AF61(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 61)
#define GPIO_DECLARE_AF62(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 62)
#define GPIO_DECLARE_AF63(mode, bind, name) GPIO_DECLARE_AFX(mode, bind, name, 63)


#define GPIO_HANDLE(name) ((int)(&gpio_##name))

#define GPIO_SET(name, high) gpio_set(#name, high);
#define GPIO_GET(name) gpio_get(#name)


int gpio_cfg(const char *name);
int gpio_set(const char *name, int high);
int gpio_get(const char *name);
int gpio_inv(const char *name);

//name must not be dynamic string
#define gpio_cfg_fast(name) gpio_cfg_h(GPIO_HANDLE(name))
#define gpio_set_fast(name, high) gpio_set_h(GPIO_HANDLE(name), high)
#define gpio_read_fast(name) gpio_read_checked(&gpio_##name)
#define gpio_get_fast(name) gpio_get_h(GPIO_HANDLE(name))
#define gpio_inv_fast(name) gpio_inv_h(GPIO_HANDLE(name))

/*
int gpio_wimg(int img, int msk);
int gpio_rimg(int msk);
int gpio_wbits(const void *img, const void *msk, int nbits);
int gpio_rbits(void *img, const void *msk, int nbits);
*/

#define GPIO_NONE 0 //not exist

/**
 * @brief Resolve a formatted GPIO name or alias of at most 15 bytes.
 * @return GPIO_NONE if missing, invalid or truncated. Pass only returned handles
 *         or GPIO_HANDLE values to the handle APIs. GPIO_NONE returns an error.
 */
int gpio_handle(const char *fmt, ...);
int gpio_cfg_h(int gpio);
int gpio_set_h(int gpio, int high);
/** @brief Return the logical level (0/1), or a negative driver error. */
int gpio_read_checked(gpio_t *gpio);
/* Legacy boolean read: not suitable for fault-sensitive inputs. */
int gpio_get_h(int gpio);
int gpio_inv_h(int gpio);
typedef struct gpio_drv_s {
	const char *name;
	int (*init)(void);
	int (*config)(const gpio_t *gpio);
	int (*set)(const gpio_t *gpio, int high);
	int (*inv)(const gpio_t *gpio);
	int (*get)(const gpio_t *gpio);
} gpio_drv_t;

extern const gpio_drv_t gpio_def;

#if CONFIG_GPIO_MCP == 1
#include "ulp/mcp23s17.h"
extern const gpio_drv_t gpio_mcp;
void gpio_mcp_init(const mcp23s17_t *mcp_bus);
extern int gpio_mcp_sel(int bus); //bus := 0..3
#endif

#if CONFIG_GPIO_HC595 == 1
#include "ulp/74hct595.h"
extern const gpio_drv_t gpio_hc595;
void gpio_hc595_init(const hc595_t *chip, void *image, int bytes);
#endif

#if CONFIG_GPIO_MBI == 1
#include "ulp/mbi5025.h"
extern const gpio_drv_t gpio_mbi;
void gpio_mbi_init(const mbi5025_t *bus, void *image, int bytes);
#endif

#if CONFIG_GPIO_PCA955X == 1
#include "ulp/pca955x.h"
extern const gpio_drv_t gpio_pca9555;
void gpio_pca9555_init(const i2c_bus_t *bus);
pca955x_t *gpio_pca9555_chip_get(int addr);

#if CONFIG_GPIO_PCA955X_IRQ == 1
int gpio_pca9555_on_update(void);
#endif

#endif

//#if CONFIG_GPIO_DUMMY == 1
extern const gpio_drv_t gpio_dummy;
#include "ulp/pca955x.h"
extern const gpio_drv_t gpio_pca9555;
void gpio_pca9555_init(const i2c_bus_t *bus);
pca955x_t *gpio_pca9555_chip_get(int addr);


int gpio_pca9555_on_update(void);

#include "ulp/pca955x.h"
extern const gpio_drv_t gpio_pca9555;
void gpio_pca9555_init(const i2c_bus_t *bus);
pca955x_t *gpio_pca9555_chip_get(int addr);


int gpio_pca9555_on_update(void);
//optionally used
typedef struct {
	int (*init)(void);
	int (*set)(int idx, int yes);
	int (*get)(int idx);
} gpio_dummy_t;
void gpio_dummy_init(const gpio_dummy_t *chip, void *image, int bytes);
//#endif

enum {
	GPIO_INIT_INVALID = -1,
	GPIO_INIT_CONFLICT = -2,
	GPIO_INIT_DRIVER = -3,
	GPIO_INIT_CONFIG = -4,
};

/** @brief 启动时检查引脚表并配置硬件。成功返回 0，首次失败立即返回负值。 */
int gpio_init(void);
#if CONFIG_LIB_SHELL == 1 && CONFIG_GPIO_CMD == 1
int gpio_cfg_mode(const char *name, const char *mode);
int gpio_set_multi(const char *filter, int high);
void gpio_dump(int hgpio);
#endif
#endif /* __GPIO_H_ */
