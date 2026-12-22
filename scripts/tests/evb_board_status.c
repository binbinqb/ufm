#include <assert.h>
#define CONFIG_DRIVER_GPIO 1
#define CONFIG_DRIVER_CAN0 1
#define CONFIG_DRIVER_CAN1 1
#define CONFIG_DRIVER_CAN2 1
#define CONFIG_DRIVER_CAN3 1
#define GPIO_DECLARE_INV(...)
#define GPIO_DECLARE_AF3(...)
#define GPIO_DECLARE_AF5(...)
#define GPIO_DECLARE(...)
#define gpio_set_fast(...)
#define CAN_CFG_DEF {0}
typedef struct { unsigned baud; } can_cfg_t;
typedef int can_status_t;
static int failed, calls;
static void init(can_cfg_t *cfg)
{
	assert(cfg->baud == 500000);
	++calls;
}

typedef struct {
	void (*init)(can_cfg_t *);
	int (*status)(can_status_t *);
} mock_bus_t;
#define BUS(n) 	static int status##n(can_status_t *status) 	{ 		(void)status; 		if (failed == n) 			return -1; 		return 0; 	} 	static mock_bus_t can##n = {init, status##n}
BUS(0);
BUS(1);
BUS(2);
BUS(3);
#include "board_cfg.c"

int main(void)
{
	for (failed = 0; failed <= 4; ++failed) {
		calls = 0;
		assert((evb_can_init() != 0) == (failed < 4));
		assert(calls == 4);
		for (int i = 0; i < 4; ++i)
			assert((can_init_status[i] != 0) == (failed == i));
	}
	return 0;
}
