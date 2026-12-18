/*
*	miaofng@2019/06/20 initial version
*/

#include "ulp/sys.h"
#include "ulp/i2c.h"

#define I2Cx I2C1
#define I2C_TIMEOUT 0x000FF
#define WAIT(event) while(!I2C_CheckEvent(I2Cx, event) && (timeout-- > 0))
/*
#define WAIT_EV5() while(!I2C_CheckEvent(I2Cx, I2C_EVENT_MASTER_MODE_SELECT) && timeout-- > 0)  //EV5
#define WAIT_EV6() while(!I2C_CheckEvent(I2Cx, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED) && timeout-- > 0) //EV6
#define WAIT_EV8() while(!I2C_CheckEvent(I2Cx, I2C_EVENT_MASTER_BYTE_TRANSMITTED) && timeout-- > 0); //EV8
#define WAIT_EV7() while(!I2C_CheckEvent(I2Cx, I2C_EVENT_MASTER_BYTE_RECEIVED)&& timeout-->0); //EV7
*/

#define GPIO_HIGH(a,b) 		a->ODR|=b
#define GPIO_LOW(a,b)		a->ODR&=~b
#define GPIO_TOGGLE(a,b) 	a->ODR^=b

/*
PC0 SDA
PC1 SCL
*/
static int init(uint32_t bps)
{
	GPIO_Init(GPIOC, GPIO_Pin_0, GPIO_Mode_Out_OD_HiZ_Slow); //SDA
	GPIO_Init(GPIOC, GPIO_Pin_1, GPIO_Mode_Out_OD_HiZ_Slow); //SCL
	CLK_PeripheralClockConfig(CLK_Peripheral_I2C1, ENABLE);
	I2C_SoftwareResetCmd(I2Cx, ENABLE);
	I2C_DeInit(I2Cx);
	I2C_Init(I2Cx, bps,
		0x00, /*OwnAddress*/
		I2C_Mode_I2C,
		I2C_DutyCycle_2, /*Specifies the duty cycle to apply in fast mode*/
		I2C_Ack_Enable,
		I2C_AcknowledgedAddress_7bit
	);
	I2C_Cmd(I2Cx, ENABLE);
	return 0;
}

static void stop(void)
{
	I2C_Cmd(I2Cx, DISABLE);
	I2C_DeInit(I2Cx);
	CLK_PeripheralClockConfig(CLK_Peripheral_I2C1, DISABLE);
	GPIO_Init(GPIOC, GPIO_Pin_1, GPIO_Mode_In_PU_No_IT); //SCL
	GPIO_Init(GPIOC, GPIO_Pin_0, GPIO_Mode_In_PU_No_IT); //SDA
	GPIO_HIGH(GPIOC, GPIO_Pin_1);
	GPIO_HIGH(GPIOC, GPIO_Pin_0);
}

// return non-zero in case chip is busy
static int poll(uint8_t chip)
{
	uint8_t busy = 1;
	int16_t timeout = I2C_TIMEOUT;
	I2C_ClearFlag(I2Cx, I2C_FLAG_AF);
	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT(I2C_EVENT_MASTER_MODE_SELECT);
	if(timeout > 0) {
		I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
		WAIT(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);
		busy = (timeout <= 0) ? 1 : 0;
		//Check Acknowledge Failure flag
		busy += (I2C_GetFlagStatus(I2Cx, I2C_FLAG_AF) != 0x00) ? 1 : 0;
		I2C_GenerateSTOP(I2Cx, ENABLE);
	}
	return busy;
}

static int wbuf(uint8_t chip, uint32_t addr, uint8_t alen, const void *data, int len)
{
	const uint8_t *buffer = data;
	int16_t timeout = I2C_TIMEOUT;
	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
	WAIT(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);
	I2C_SendData(I2Cx, (uint8_t)(addr >> 8)); //MSB
	WAIT(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
	I2C_SendData(I2Cx, (uint8_t)addr); //LSB
	WAIT(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
	while(len > 0) {
		I2C_SendData(I2Cx, *buffer ++);
		WAIT(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
		len --;
	}

	I2C_GenerateSTOP(I2Cx, ENABLE);
	return 0;
}

static int rbuf(uint8_t chip, uint32_t addr, uint8_t alen, void *data, int len)
{
	uint8_t *buffer = data;
	int16_t timeout = I2C_TIMEOUT;
	I2C_AcknowledgeConfig(I2Cx, ENABLE);
	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
	WAIT(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);
	I2C_SendData(I2Cx, (uint8_t)(addr >> 8)); //MSB
	WAIT(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
	I2C_SendData(I2Cx, (uint8_t)addr); //LSB
	WAIT(I2C_EVENT_MASTER_BYTE_TRANSMITTED);

	//Reception Phase
	I2C_GenerateSTART(I2Cx, ENABLE); //Send Re-STRAT condition
	WAIT(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Receiver);
	WAIT(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED);
	while(len > 0) {
		WAIT(I2C_EVENT_MASTER_BYTE_RECEIVED);
		*buffer = I2C_ReceiveData(I2Cx);

		if(len == 1) I2C_AcknowledgeConfig(I2Cx, DISABLE);
		buffer ++;
		len --;
	}

	I2C_GenerateSTOP(I2Cx, ENABLE);
	//*pBuffer = I2C_ReceiveData(I2Cx);
	while(I2C_GetFlagStatus(I2Cx, I2C_FLAG_RXNE) == RESET&& timeout-- > 0);
	return 0;
}

const i2c_bus_t i2c1 = {
	.init = init,
	.stop = stop,
	.poll = poll,
	.wbuf = wbuf,
	.rbuf = rbuf,
};
