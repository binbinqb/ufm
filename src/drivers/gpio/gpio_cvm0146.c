#include "ulp/sys.h"
#include "ulp/gpio.h"

typedef struct {
	PinsDrvType *port;
	ClockDrv_NamesType clock;
} port_t;

static const port_t ports[] = {
	{ &cvm_mcu.pta, CLOCKDRV_PORTA },
	{ &cvm_mcu.ptb, CLOCKDRV_PORTB },
	{ &cvm_mcu.ptc, CLOCKDRV_PORTC },
	{ &cvm_mcu.ptd, CLOCKDRV_PORTD },
	{ &cvm_mcu.pte, CLOCKDRV_PORTE },
};

/* Accept ULP names (PA03) and the board manual's PTA3 notation. */
static const port_t *resolve(const char *bind, unsigned *pin)
{
	if (!bind || *bind++ != 'P')
		return NULL;
	if (*bind == 'T')
		++bind;
	if (*bind < 'A' || *bind > 'E')
		return NULL;
	const port_t *port = &ports[*bind++ - 'A'];
	if (*bind < '0' || *bind > '9')
		return NULL;
	unsigned index = *bind++ - '0';
	if (*bind >= '0' && *bind <= '9')
		index = index * 10 + (*bind++ - '0');
	if (*bind || index >= PORT_PCR_COUNT)
		return NULL;
	*pin = index;
	return port;
}

static int pin_set(const gpio_t *gpio, int high)
{
	unsigned pin;
	const port_t *port = resolve(gpio->bind, &pin);
	if (!port)
		return -1;
	if (high)
		PinsDrv_SetPin(port->port, pin);
	else
		PinsDrv_ClearPin(port->port, pin);
	return 0;
}

static int pin_get(const gpio_t *gpio)
{
	unsigned pin;
	const port_t *port = resolve(gpio->bind, &pin);
	return port ? PinsDrv_ReadPin(port->port, pin) : -1;
}

static int pin_inv(const gpio_t *gpio)
{
	unsigned pin;
	const port_t *port = resolve(gpio->bind, &pin);
	if (!port)
		return -1;
	PinsDrv_TogglePin(port->port, pin);
	return 0;
}

static int pin_config(const gpio_t *gpio)
{
	unsigned pin;
	const port_t *port = resolve(gpio->bind, &pin);
	if (!port)
		return -1;

	PinsDrv_MuxType mux = PINSDRV_MUX_AS_GPIO;
	PinsDrv_InternalPullModeType pull = PINSDRV_INTERNAL_NO_PULL;
	PinsDrv_InterruptConfigType irq = PINSDRV_DMA_INT_DISABLED;
	bool output = false;
	bool open_drain = false;
	switch (gpio->mode) {
	case GPIO_AIN:
	case GPIO_AOUT:
		mux = PINSDRV_PIN_DISABLED;
		break;
	case GPIO_DIN:
		break;
	case GPIO_IPD:
	case GPIO_QPD:
	case GPIO_QP1:
		pull = PINSDRV_INTERNAL_PULL_DOWN;
		if (gpio->mode == GPIO_QPD)
			irq = PINSDRV_INT_RISING_EDGE;
		if (gpio->mode == GPIO_QP1)
			irq = PINSDRV_INT_LOGIC_ONE;
		break;
	case GPIO_IPU:
	case GPIO_QPU:
	case GPIO_QP0:
		pull = PINSDRV_INTERNAL_PULL_UP;
		if (gpio->mode == GPIO_QPU)
			irq = PINSDRV_INT_FALLING_EDGE;
		if (gpio->mode == GPIO_QP0)
			irq = PINSDRV_INT_LOGIC_ZERO;
		break;
	case GPIO_PP0:
	case GPIO_PP1:
	case GPIO_OD0:
	case GPIO_OD1:
		output = true;
		open_drain = gpio->mode == GPIO_OD0 || gpio->mode == GPIO_OD1;
		break;
	case GPIO_AFIN:
	case GPIO_AFPP:
	case GPIO_AFOD:
		if (gpio->afx < PINSDRV_MUX_ALT2 || gpio->afx > PINSDRV_MUX_ALT7)
			return -1;
		mux = (PinsDrv_MuxType)gpio->afx;
		open_drain = gpio->mode == GPIO_AFOD;
		break;
	default:
		return -1;
	}

	ClockDrv_ModuleClkConfigType clock = { .gating = true };
	if (!ClockDrv_ConfigureClock(&cvm_mcu.clockDrv, port->clock, &clock))
		return -1;

	PinsDrvType *pins = port->port;
	PinsDrv_SetPinIntSel(pins, pin, PINSDRV_DMA_INT_DISABLED);
	PinsDrv_SetPinDirection(pins, pin, 0);
	PinsDrv_SetPullSel(pins, pin, pull);
	PortReg_SetPcrOde(pins->port, pin, open_drain);
	if (output) {
		/* Preload the physical level before enabling the output driver. */
		bool initial = gpio->mode == GPIO_PP1 || gpio->mode == GPIO_OD1;
		pin_set(gpio, initial ^ gpio->invt);
	}
	PinsDrv_SetMuxModeSel(pins, pin, mux);
	if (output)
		PinsDrv_SetPinDirection(pins, pin, 1);
	PinsDrv_ClearPinIntFlagCmd(pins, pin);
	PinsDrv_SetPinIntSel(pins, pin, irq);
	return 0;
}

const gpio_drv_t gpio_def = {
	.name = "CVM0146",
	.config = pin_config,
	.set = pin_set,
	.get = pin_get,
	.inv = pin_inv,
};
