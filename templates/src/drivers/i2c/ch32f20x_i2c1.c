/*
*	miaofng@2019/06/20 initial version
*   miaofng@2022/09/15 port to ch32f20x
*/

#include "ulp/sys.h"
#include "ulp/i2c.h"
#include "ch32f20x_rcc.h"
#include "ch32f20x_i2c.h"

#define I2Cx I2C1
#define I2C_TIMEOUT 100
#define WAIT(event) while(!I2C_CheckEvent(I2Cx, event) && (time_left(deadline) > 0))
#define WAIT_AND_VERIFY(event) do {\
	WAIT(event);\
	sys_verify(time_left(deadline) > 0);\
} while(0)

static int init(uint32_t bps)
{
	I2C_InitTypeDef I2C_InitTSturcture = {0};
	RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);

	I2C_InitTSturcture.I2C_ClockSpeed = bps;
	I2C_InitTSturcture.I2C_Mode = I2C_Mode_I2C;
	I2C_InitTSturcture.I2C_DutyCycle = I2C_DutyCycle_2; /*Specifies the duty cycle to apply in fast mode*/
	I2C_InitTSturcture.I2C_OwnAddress1 = 0; /*use by i2c slave mode*/
	I2C_InitTSturcture.I2C_Ack = I2C_Ack_Enable;
	I2C_InitTSturcture.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
	I2C_Init(I2Cx, &I2C_InitTSturcture);

	I2C_Cmd(I2Cx, ENABLE);
	I2C_AcknowledgeConfig(I2Cx, ENABLE);
	return 0;
}

static void stop(void)
{
	I2C_Cmd(I2Cx, DISABLE);
	I2C_DeInit(I2Cx);
}

// return non-zero in case chip is busy
static int poll(uint8_t chip)
{
	int ecode = -1;
	time_t deadline = time_get(2);

	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_MODE_SELECT);

	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);
	ecode = 0;
error:
	I2C_GenerateSTOP(I2Cx, ENABLE);
	return ecode;
}

static int wbuf(uint8_t chip, uint32_t addr, uint8_t alen, const void *data, int len)
{
	int ecode = -1;
	const uint8_t *buffer = data;
	time_t deadline = time_get(I2C_TIMEOUT);

	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);

	//send addr
	for(int i = 0; i < alen; i ++) { //MSB 1st
		int rshift = (alen - i - 1) << 3; //(2 - 0 - 1) * 8
		I2C_SendData(I2Cx, (uint8_t)(addr >> rshift));
		WAIT_AND_VERIFY(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
	}

	//send data
	while(len > 0) {
		I2C_SendData(I2Cx, *buffer ++);
		WAIT_AND_VERIFY(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
		len --;
	}

	ecode = 0;
error:
	I2C_GenerateSTOP(I2Cx, ENABLE);
	return ecode;
}

static int rbuf(uint8_t chip, uint32_t addr, uint8_t alen, void *data, int len)
{
	int ecode = -1;
	uint8_t *buf = data;
	time_t deadline = time_get(I2C_TIMEOUT);
	I2C_AcknowledgeConfig(I2Cx, ENABLE);
	I2C_GenerateSTART(I2Cx, ENABLE);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Transmitter);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED);

	//send addr
	for(int i = 0; i < alen; i ++) { //MSB 1st
		int rshift = (alen - i - 1) << 3; //(2 - 0 - 1) * 8
		I2C_SendData(I2Cx, (uint8_t)(addr >> rshift));
		WAIT_AND_VERIFY(I2C_EVENT_MASTER_BYTE_TRANSMITTED);
	}

	//Reception Phase
	I2C_GenerateSTART(I2Cx, ENABLE); //Send Re-STRAT condition
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_MODE_SELECT);
	I2C_Send7bitAddress(I2Cx, chip, I2C_Direction_Receiver);
	WAIT_AND_VERIFY(I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED);
	while(len > 0) {
		if(len == 1) I2C_AcknowledgeConfig(I2Cx, DISABLE);
		WAIT_AND_VERIFY(I2C_EVENT_MASTER_BYTE_RECEIVED);
		*buf = I2C_ReceiveData(I2Cx);
		buf ++;
		len --;
	}

	//*pBuffer = I2C_ReceiveData(I2Cx);
	//while(I2C_GetFlagStatus(I2Cx, I2C_FLAG_RXNE) == RESET && (time_left(deadline) > 0));

	ecode = 0;
error:
	I2C_GenerateSTOP(I2Cx, ENABLE);
	return ecode;
}

const i2c_bus_t i2c1 = {
	.init = init,
	.stop = stop,
	.poll = poll,
	.wbuf = wbuf,
	.rbuf = rbuf,
};
