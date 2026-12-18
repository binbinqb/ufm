/*
* 	miaofng@2019-10-17 initial version
*		LIS3DHTR, MEMS motion sensor
*		interface: spi, 10Mhz, 8bit, CPOL=1(sck high idle), CPHA=1(strobe at 2nd edge of sck), msb first
*		fifo: 32level x 3(XYZ)
*		INT1 = motion detection, poll
*		INT2 = free-fall
*/

#include "ulp/sys.h"
#include "lis3dh.h"
#include "common/byteorder.h"
#include "ulp/spi.h"
#include "ulp/gpio.h"
#include "hpcard.h"

#define CFG_WITH_INT 0

//for motion detection, high pass filter enabled
#define CFG_INT1_THS_MIN (hpcard_config.move_min_mG) //unit: mG
#define CFG_INT1_DUR_MIN (hpcard_config.move_min_mS) //unit: mS

/* l = 1/2 * g * t * t
 50mS -> 0.012m
100mS -> 0.049m
150mS -> 0.110m
200mS -> 0.196m
250mS -> 0.306m
300mS -> 0.441m
350mS -> 0.600m
400mS -> 0.784m
450mS -> 0.992m
500mS -> 1.225m
550mS -> 1.482m
600mS -> 1.764m
650mS -> 2.070m
700mS -> 2.401m
750mS -> 2.756m
800mS -> 3.136m
*/

//for free fall detection, high pass filter disabled
#define CFG_INT2_THS_MAX (hpcard_config.fall_max_mG) //unit: mG
#define CFG_INT2_DUR_MIN (hpcard_config.fall_min_mS) //unit: mS

static lis_scale_t lis_scale;

#define STATUS_REG_AUX 0x07
#define OUT_ADC1_L 0x08
#define OUT_ADC1_H 0x09
#define OUT_ADC2_L 0x0A
#define OUT_ADC2_H 0x0B
#define OUT_ADC3_L 0x0C
#define OUT_ADC3_H 0x0D

#define WHO_AM_I 0x0F
#define CTRL_REG0 0x1E
#define TEMP_CFG_REG 0x1F
#define CTRL_REG1 0X20
#define CTRL_REG2 0X21
#define CTRL_REG3 0X22
#define CTRL_REG4 0X23
#define CTRL_REG5 0X24
#define CTRL_REG6 0X25
#define REFERENCE 0X26
#define STATUS_REG 0x27

#define OUT_X_L 0x28
#define OUT_X_H 0x29
#define OUT_Y_L 0x2A
#define OUT_Y_H 0x2B
#define OUT_Z_L 0x2C
#define OUT_Z_H 0x2D

#define FIFO_CTRL_REG 0x2E
#define FIFO_SRC_REG 0x2F

#define INT1_CFG 0x30
#define INT1_SRC 0x31
#define INT1_THS 0x32
#define INT1_DURATION 0X33

#define INT2_CFG 0x34
#define INT2_SRC 0x35
#define INT2_THS 0x36
#define INT2_DURATION 0x37

#define CLICK_CFG 0x38
#define CLICK_SRC 0x39
#define CLICK_THS 0x3A
#define TIME_LIMIT 0x3B
#define TIME_LATENCY 0x3C
#define TIME_WINDOW 0x3D

#define ACT_THS 0x3E
#define INACT_DUR 0x3F

#define W_REGISTER 0x00
#define R_REGISTER 0x80
#define WI_REGISTER (W_REGISTER | 0x40) //addr auto inc
#define RI_REGISTER (R_REGISTER | 0x40)

#define CTRL5_BOOT          0x80
#define CTRL5_FIFO_EN       0x40
#define CTRL5_INT1_LAT      0x08 //LIR_INT1
#define CTRL5_INT1_D4D      0x04
#define CTRL5_INT2_LAT      0x02 //LIR_INT2
#define CTRL5_INT2_D4D      0x01

#define CTRL6_INT2_CLICK    0x80
#define CTRL6_INT2_IA1      0x40
#define CTRL6_INT2_IA2      0x20
#define CTRL6_INT2_BOOT     0x10
#define CTRL6_INT2_ACT      0x08
#define CTRL6_INTx_LOWLVL 0x02

#define WHO_AM_I_LIS3DH 0x33

#define INTx_CFG_AOI_OR     0x00
#define INTx_CFG_AOI_AND    0x80
#define INTx_CFG_6D_MOV     0x40
#define INTx_CFG_6D_POS     0xA0
#define INTx_CFG_ZHIE       0x20
#define INTx_CFG_ZLIE       0x10
#define INTx_CFG_YHIE       0x08
#define INTx_CFG_YLIE       0x04
#define INTx_CFG_XHIE       0x02
#define INTx_CFG_XLIE       0x01

#define INTx_SRC_IA         0x40
#define INTx_SRC_ZH         0x20
#define INTx_SRC_ZL         0x10
#define INTx_SRC_YH         0x08
#define INTx_SRC_YL         0x04
#define INTx_SRC_XH         0x02
#define INTx_SRC_XL         0x01

#if CONFIG_CPU_STM8L == 1
/*pinmap
PD1 MEMS_CS
PD2 MEMS_IRQ1, poll
PD3 MEMS_IRQ2, falling edge trig
*/

GPIO_DECLARE(GPIO_PP1, PD1, MEMS_CS)
GPIO_DECLARE(GPIO_IPU, PD2, MEMS_IRQ1)

#if CFG_WITH_INT == 1
GPIO_DECLARE(GPIO_QPU, PD3, MEMS_IRQ2)
#else
GPIO_DECLARE(GPIO_IPU, PD3, MEMS_IRQ2)
#endif

#define CS_SET_H() GPIOD->ODR |= (1 << 1)
#define CS_SET_L() GPIOD->ODR &= ~(1 << 1)
#endif

void lis_bus_init(void)
{
#if CONFIG_CPU_STM8L == 1
	char cr1 = \
		SPI_FirstBit_MSB | \
		SPI_BaudRatePrescaler_2 | \
		SPI_CPOL_High | \
		SPI_CPHA_2Edge | \
		SPI_Mode_Master;

	char cr2 = \
		SPI_Direction_2Lines_FullDuplex | \
		SPI_NSS_Soft | SPI_CR2_SSI;

	//SCK(PB5), MOSI(PB6) = PP1
	GPIOB->DDR |= 0x60; //0110 0000
	GPIOB->CR1 |= 0x60; //push-pull
	GPIOB->CR2 |= 0x60; //10MHz

	/*
	!!!MISO(PB7) = IPU!!!
	according to nrf driver experiment:
	MISO(PB7)=DIN, IDD@halt = 140uA
	MISO(PB7)=IPU or PP0, IDD@halt = 25uA
	*/
	GPIOB->DDR &= ~0x80;
	GPIOB->CR1 |= 0x80; //pull-up
	GPIOB->CR2 &= ~0X80;

	CLK->PCKENR1 |= 1 << 4; //PCKEN14 = SPI1
	SPI1->CR1 = cr1;
	SPI1->CR2 = cr2;
	SPI1->CR1 |= SPI_CR1_SPE;
#endif
}

void lis_bus_halt(void)
{
	CS_SET_H();
#if CONFIG_CPU_STM8L == 1
	SPI1->CR1 &= ~ SPI_CR1_SPE; //DISABLE SPI
	CLK->PCKENR1 &= ~(1 << 4); //PCKEN14 = SPI1
#endif
}

#if CONFIG_CPU_STM8L == 1
#define SPI_RREG() SPI_WREG(0x00)
static inline char SPI_WREG(char val) {
	SPI1->DR = val;
	while((SPI1->SR & 0x01) == 0); //bit0: RXNE
	return SPI1->DR;
}
#endif

static void lis_wreg(char reg, char value)
{
	CS_SET_L();
	SPI_WREG(W_REGISTER + reg);
	SPI_WREG(value);
	CS_SET_H();
}

static char lis_rreg(char reg)
{
	CS_SET_L();
	SPI_WREG(R_REGISTER + reg);
	char value = SPI_RREG();
	CS_SET_H();
	return value;
}

static void lis_rbuf(char reg, void *pbuf, int bytes)
{
	char *buf = pbuf;

	CS_SET_L();
	SPI_WREG(RI_REGISTER + reg);
	for(int i = 0; i < bytes; i ++) {
		buf[i] = SPI_RREG();
	}
	CS_SET_H();
}

void lis_init(lis_scale_t scale, lis_odr_t odr)
{
	lis_scale = scale;
	lis_bus_init();

	//self reg r/w test
	char id = lis_rreg(WHO_AM_I);
	sys_assert(id == WHO_AM_I_LIS3DH);

	char test = 0x7a;
	lis_wreg(INT1_THS, test);
	char echo = lis_rreg(INT1_THS);
	sys_assert(echo = test);

	lis_wreg(CTRL_REG1, 0x07 | ((char) odr << 4)); //ODR = 100HZ
	//lis_wreg(CTRL_REG2, 0x09); //IA1/FIFO = HPF
	//lis_wreg(CTRL_REG2, 0x00);
	lis_wreg(CTRL_REG2, 0x01); //only IA1 = HPF
	lis_wreg(CTRL_REG3, 0x40); //INT1 = AOI1
	lis_wreg(CTRL_REG4, 0x00 | ((char) scale << 4)); //FS = ±2 g
	lis_wreg(CTRL_REG5, CTRL5_INT1_LAT | CTRL5_INT2_LAT); //INT1 = latched
	lis_wreg(CTRL_REG6, CTRL6_INT2_IA2 | CTRL6_INTx_LOWLVL); //INT2 = AOI2, INT1/2 = active low

	/*Dummy read to force the HP filter to
	current acceleration value
	(i.e. set reference acceleration/tilt value) */
	echo = lis_rreg(REFERENCE);

	//INT1 used as motion detection
	lis_wreg(INT1_THS, CFG_INT1_THS_MIN/16); //16mG/Div@FS_2G, 32mG@FS_4G, 62mG@FS_8G, 186mG@FS_16G
	lis_wreg(INT1_DURATION, CFG_INT1_DUR_MIN / 10); //Duration = 0
	lis_wreg(INT1_CFG, INTx_CFG_AOI_OR | INTx_CFG_ZHIE | INTx_CFG_YHIE | INTx_CFG_XHIE); //0x2A

	//INT2 used as Free-Fall
	lis_wreg(INT2_THS, CFG_INT2_THS_MAX/16); //100mG, 16mG/Div@FS_2G
	lis_wreg(INT2_DURATION, CFG_INT2_DUR_MIN / 10); // 5*1/ODR =  50mS, 0.5*g*t^2 = 0.012m
	lis_wreg(INT2_CFG, INTx_CFG_AOI_AND | INTx_CFG_ZLIE | INTx_CFG_YLIE | INTx_CFG_XLIE);

	//debug
	while(0) {
		lis_data_t data;
		lis_read(&data);
		printf("x = %04dmG, y = %04dmG, z = %04dmG\n", data.x, data.y, data.z);
	}
}

void lis_read(lis_data_t *pdata)
{
	lis_rbuf(OUT_X_L, pdata, sizeof(lis_data_t));
	if(host_is_big_endian()) {
		pdata->x = (int16_t) swab16((uint16_t) pdata->x);
		pdata->y = (int16_t) swab16((uint16_t) pdata->y);
		pdata->z = (int16_t) swab16((uint16_t) pdata->z);
	}

	//x * 4000mg / 65536 * (1 << scale)
	pdata->x = (int16_t)(((int32_t) pdata->x * 4000) >> (16 - (int)lis_scale));
	pdata->y = (int16_t)(((int32_t) pdata->y * 4000) >> (16 - (int)lis_scale));
	pdata->z = (int16_t)(((int32_t) pdata->z * 4000) >> (16 - (int)lis_scale));
}

int lis_has_motion(void)
{
	lis_bus_init();
	uint8_t src = lis_rreg(INT1_SRC);
	lis_bus_halt();
	return (src & INTx_SRC_IA) ? 1 : 0;
}

int lis_has_freefall(void)
{
	lis_bus_init();
	uint8_t src = lis_rreg(INT2_SRC);
	lis_bus_halt();
	return (src & INTx_SRC_IA) ? 1 : 0;
}

#if CFG_WITH_INT == 1
__weak void lis_isr_on_freefall(void){
	while(1);
};

#if CONFIG_CPU_STM8L == 1
INTERRUPT_HANDLER(EXTI3_IRQHandler, 11)
{
	//EXTI_ClearITPendingBit(EXTI_IT_Pin2);
	EXTI->SR1 = EXTI_IT_Pin3;
#endif

	lis_isr_on_freefall();
	//spi is halted, spi access is impossible
}
#endif
