/**
 *  2022-07-20 miaofng initial version
 */

#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "linux/hashtable.h"
#include "linux/jhash.h"
#include "ulp/74hct595.h"
#include "ulp/spi.h"
#include "ulp/can.h"
#include "ulp/nvm.h"
#include "ulp/os.h"
#include "shell/cmd.h"
#include "shell/shell.h"
#include "bcmplc.h"
#include <string.h>


static bcm_state_t bcm_state;
static bcm_state_t bcm_state_test;
static time_t bcm_state_timer = 0;

static __nvm char bcm_name[9] = "?UNSET";
__nvm uint16_t bcm_rcx_ms = 100;
__nvm uint16_t bcm_cax_ms = 5000;

static can_msg_t bcm_msg_ack;
static can_msg_t bcm_msg_rpt;
#define bcm_rpt ((bcmplc_rpt_t *)(bcm_msg_rpt.data))

static cnsl_fifo_t bcm_cnsl_can = {
	.rx_fifo_sz = 256,
	.tx_fifo_sz = 8,
	.tx_timeout_ms = 10,
};

static uint32_t bcm_sql; //sql record id
static struct {
	int test_end : 1;
	int test_ng  : 1;
	int estop    : 1; //estop button is pressed, highest priority
	int lost_ping: 1; //can_id_ping not recv
} bcm_status;

static bcm_req_gpio_t bcm_req_gpio_para;
static bcm_req_test_t bcm_req_test_para;

static int update_gpio_status(void);
static int bcm_on_ping_timeout(void);
void bcm_report_status(void);

int bcm_switch_to_state(bcm_state_t new_state)
{
	int ecode = 0;
	sys_verify(new_state != bcm_state);  //no needs to switch

	ecode = -1;
	switch(new_state) {
	case BCM_STATE_INIT:
		led_combine(0);
		led_y(LED_EXT_R);
		led_y(LED_EXT_G);
		led_y(LED_EXT_Y);
		led_combine(
			(1 << LED_EXT_R) |
			(1 << LED_EXT_G) |
			(1 << LED_EXT_Y)
		);
		break;
	case BCM_STATE_PASS:
		bcm_state_test = new_state;
		bcm_status.test_ng  = 0;
		bcm_status.test_end = 1;
		led_y(LED_EXT_G);
		break;
	case BCM_STATE_FAIL:
		bcm_state_test = new_state;
		bcm_status.test_ng  = 1;
		bcm_status.test_end = 1;
		led_y(LED_EXT_R);
		break;
	case BCM_STATE_BUSY:
		bcm_state_test = new_state;
		bcm_status.test_ng  = 0;
		bcm_status.test_end = 0;
		led_f(LED_EXT_Y);
		break;

	case BCM_STATE_ESTP:
		{
			#if CONFIG_PDIOX2BCMPLC == 1
			bsp_set_gpio(BSP_GPO_CP, 0);
			#else
			extern gpio_t gpio_CP;
			gpio_set_fast(CP, 0);
			#endif
			bcm_report_status(); //report it to bcmctrl asap to turn off the power
		}
		led_f(LED_EXT_R);
		break;
	case BCM_STATE_LOST:
		led_f(LED_EXT_R);
		//led_y(LED_R);
		break;
	default:
		sys_assert(1 == 0);
	}

	bcm_state = new_state;
	ecode = 0;
error:
	//if(bcm_state == bcm_state_test) led_n(LED_R);
	if(bcm_state != bcm_state_test) bcm_state_timer = time_get(BCM_STATE_HOLD_MS);
	return ecode;
}

int bcm_power_on_check(void)
{
	//all these signal should be in logic 0 state
	#define sensor_list_sz (sizeof(sensor_list) /sizeof(sensor_list[0]))
	static const char *const sensor_list[] = {
		/*"SP+", "SA+", "SM+", "RST", "EMG",*/
		"UE"
	};

	int has_hw_fault = 0;
	for(int i = 0; i < sensor_list_sz; i ++) {
		int yes = gpio_get(sensor_list[i]);
		if(yes) {
			has_hw_fault = 1;
			break;
		}
	}

	if(has_hw_fault) bcm_switch_to_state(BCM_STATE_FAIL);
	else bcm_switch_to_state(BCM_STATE_PASS);
	return 0;
}

int bcm_on_set_FORCE_NG(int gpio, int yes)
{
	if(yes) bcm_switch_to_state(BCM_STATE_FAIL);
	return GPIO_OVER;
}

static int bcm_on_req_name(void)
{
	int bytes = strlen(bcm_name);
	bytes = bytes > 8 ? 8 : bytes;
	memcpy(bcm_msg_rpt.data, bcm_name, bytes);

	bcm_msg_rpt.id  = BCM_CAN_ID_RET(BCM_REQ_NAME);
	bcm_msg_rpt.dlc = bytes;
	bsp_can->send(&bcm_msg_rpt);
	return 0;
}

/**
 * @brief 状态上报函数
 * @details 上报以下信息:
 *   - GPIO状态
 *   - 警告状态
 *   - 急停状态
 *   - 测试状态
 *   - 按键状态
 *   - 槽位信息
 */
void bcm_report_status(void)
{
	if(bcm_status.estop) {
		bcm_msg_rpt.id  = CAN_ID_ESTOP;
		bcm_msg_rpt.dlc = 0;
		bsp_can->send(&bcm_msg_rpt);
	}

	//fill the report contents
	bcm_rpt->gpio     = bsp_get_gpio_all();
	bcm_rpt->has_warn = cmd_wdt_is_timeout();
	bcm_rpt->estop    = bcm_status.estop;
	bcm_rpt->test_ng  = bcm_status.test_ng;
	bcm_rpt->test_end = bcm_status.test_end;
	bcm_rpt->pressed  = bsp_pressed;
	bcm_rpt->slot     = bsp_get_idx();

	//note: may send fail in case tx fifo empty
	bcm_msg_rpt.id  = CAN_ID_RPT;
	bcm_msg_rpt.dlc = sizeof(bcmplc_rpt_t);
	bsp_can->send(&bcm_msg_rpt);
}

static int bcm_on_ping(void)
{
	led_off(LED_ERR);
	bcm_report_status();
	bcm_on_req_name();
	bcm_status.lost_ping = 0;
	sys_alarm(BCM_PING_TIMEOUT_MS, bcm_on_ping_timeout);
	return 0;
}

/**
 * @brief 心跳超时处理函数
 * @return 0:成功
 * @details 当未收到主机心跳时:
 *   1. 设置通信丢失标志
 *   2. 点亮错误指示灯
 */
static int bcm_on_ping_timeout(void)
{
	bcm_status.lost_ping = 1;
	led_on(LED_ERR);
	return 0;
}

static int bcm_on_req_uuid(void)
{
	int uuid = sys_uuid();
	memcpy(bcm_msg_rpt.data, &uuid, sizeof(uuid));

	bcm_msg_rpt.id  = BCM_CAN_ID_RET(BCM_REQ_UUID);
	bcm_msg_rpt.dlc = sizeof(uuid);
	while(bsp_can->send(&bcm_msg_rpt));
	return 0;
}

/**
 * @brief 测试请求处理函数
 * @return 0:成功
 * @details 处理测试请求:
 *   1. 保存SQL ID
 *   2. 切换到BUSY状态
 *   3. 准备开始测试
 */
static int bcm_on_req_test(void)
{
	sys_irq_state_t irq_state1 = sys_irq_save();
	bcm_sql = bcm_req_test_para.sql_id;
	sys_irq_restore(irq_state1);
	bcm_switch_to_state(BCM_STATE_BUSY);
	return 0;
}

/**
 * @brief GPIO请求处理函数
 * @return 0:成功
 * @details 处理GPIO控制请求:
 *   1. 获取GPIO索引和状态
 *   2. 执行GPIO设置
 *   3. 上报执行结果
 */
static int bcm_on_req_gpio(void)
{
	sys_irq_state_t irq_state2 = sys_irq_save();
	int idx = bcm_req_gpio_para.idx;
	int yes = bcm_req_gpio_para.yes;

#if CONFIG_PDIOX2BCMPLC == 1
	/*to compatible with the traditional bcmplc board*/
	idx = bsp_gpio_remap(idx);
#endif

	sys_irq_restore(irq_state2);
	bsp_set_gpio(idx, yes);
	bcm_on_ping();
	return 0;
}

static int bcm_on_cnsl_cmd(can_msg_t *msg)
{
	buf_push(&bcm_cnsl_can.rx_fifo, msg->data, msg->dlc);
	return 0;
}

static int bcm_on_cnsl_ack(const uint8_t *data, int bytes)
{
	bcm_msg_ack.dlc = bytes;
	memcpy(bcm_msg_ack.data, data, bytes);
	while(bsp_can->send(&bcm_msg_ack));
	return 0;
}

#if WITH_CAN_CFG == 1
static int bcm_on_iocfg(const void *para)
{
	bcmplc_cfg_t iocfg = {
		.word = (uint32_t) para,
	};

	bsp_set_gpo(iocfg.gpo, iocfg.yes);
}
#endif

/**
 * @brief CAN消息接收中断处理函数
 * @param canx CAN总线对象
 * @param msg 接收到的CAN消息
 * @details 处理以下类型的CAN消息:
 *   - CAN_ID_PING: 心跳消息
 *   - CAN_ID_CMD: 控制台命令
 *   - CAN_ID_NAME: 名称请求
 *   - CAN_ID_UUID: UUID请求
 *   - CAN_ID_TEST: 测试请求
 *   - CAN_ID_GPIO: GPIO控制请求
 */
void bcm_on_can_rx_isr(const can_bus_t *canx, can_msg_t *msg)
{
	switch(msg->id) {
	case CAN_ID_PING:
		if(msg->dlc) sys_verify(msg->data[0] == BCM_IDX_PLC);
		sys_alarm(0, bcm_on_ping);
		break;
	case CAN_ID_CMD:
		bcm_on_cnsl_cmd(msg);
		break;

	case CAN_ID_NAME:
		sys_alarm(0, bcm_on_req_name);
		break;
	case CAN_ID_UUID:
		sys_alarm(0, bcm_on_req_uuid);
		break;
	case CAN_ID_TEST:
		sys_verify(msg->dlc == sizeof(bcm_req_test_t));
		memcpy(&bcm_req_test_para, msg->data, sizeof(bcm_req_test_t));
		sys_alarm(0, bcm_on_req_test);
		break;
	case CAN_ID_GPIO:
		sys_verify(msg->dlc == sizeof(bcm_req_gpio_t));
		memcpy(&bcm_req_gpio_para, msg->data, sizeof(bcm_req_gpio_t));
		sys_alarm(0, bcm_on_req_gpio);
		break;
	default:
		sys_verify(1 == 0);
		break;
	}

error:
	return;
}

static void bcm_init(void)
{
	bcm_power_on_check();
	bcm_switch_to_state(BCM_STATE_INIT);
	cmd_opt_prefix("plc_");

	//prepare for bcm_msg_ack
	memset(&bcm_msg_ack, 0x00, sizeof(can_msg_t));
	bcm_msg_ack.id  = CAN_ID_ACK;
	memset(&bcm_msg_rpt, 0x00, sizeof(can_msg_t));
	memset(&bcm_msg_rpt, 0x00, sizeof(can_msg_t));

	bsp_can->ioctl(CAN_IOCTL_ISR_RX0, bcm_on_can_rx_isr);
	bcm_cnsl_can.tx = bcm_on_cnsl_ack;
	console_t *console = console_register_fifo(&bcm_cnsl_can, "CAN");
//	shell_register_ex(console,
//		bcm_cnsl_can.rx_fifo_sz,
//		bcm_cnsl_can.rx_fifo_sz,
//		SHELL_CONFIG_MUTE
//	);

	if(nvm_is_null()) {
		bcm_rcx_ms = 100;
		bcm_cax_ms = 5000;
	}

	printf("%16s = '%s'\n", "name", bcm_name);
	printf("%16s = %d\n", "slot", bsp_get_idx());
	printf("%16s = %d\n", "pressed", bsp_pressed);
	printf("%16s = %d\n", "RCx_ms", bcm_rcx_ms);
	printf("%16s = %d\n", "CAx_ms", bcm_cax_ms);

	//valve init
#if CONFIG_PDIOX2BCMPLC == 1
	bsp_set_gpio(BSP_GPO_CAp, 0);
	bsp_set_gpio(BSP_GPO_CAn, 1);
	bsp_set_gpio(BSP_GPO_CP , 0);
#else
	gpio_set("CA-", 1);
	gpio_set("CP" , 0);
	gpio_set("CM" , 0);
#endif
	sys_alarm(BCM_PING_TIMEOUT_MS, bcm_on_ping_timeout);
}

static void bcm_update(void)
{
#if CONFIG_PDIOX2BCMPLC == 1
	bcm_status.estop = bsp_get_gpio(BSP_GPI_EMG);
#else
	extern gpio_t gpio_EMG;
	bcm_status.estop = gpio_get_fast(EMG);
#endif

#if CONFIG_BCMPLC_MINI == 1
	bcm_status.estop = 0;
#endif
//	if(bcm_status.estop) bcm_switch_to_state(BCM_STATE_ESTP);
//	else if(bcm_status.lost_ping) bcm_switch_to_state(BCM_STATE_LOST);
//	else {
//		//switch back from error to normal test state display
//		if(bcm_state_timer && (time_left(bcm_state_timer) < 0)) {
//			bcm_state_timer = 0;
//			bcm_switch_to_state(bcm_state_test);
//		}
//	}
}

int main(void)
{
	sys_init();
	bsp_init();
	bcm_init();
	__enable_interrupt();
	while(1) {
		sys_update();
		bsp_update();
		bcm_update();
	}
}

#include "shell/cmd.h"
/**
 * @brief BCM调试命令处理函数
 * @param argc 参数数量
 * @param argv 参数数组
 * @return 0:成功
 * @details 支持以下命令:
 *   - bcm name xx: 配置设备名称
 *   - bcm test: 设置测试SQL ID(调试用)
 */
static int cmd_bcm_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"bcm name xx             config fixture name\n"
		"bcm test                set sql_id, only for debug\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_NAME,
		CMD_TEST,
	};

	const char *cmd_list[] = {"name", "test"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_NAME:
		if(argc > 2) {
			int bytes = strlen(argv[2]);
			sys_verify(bytes < sizeof(bcm_name) - 1);
			strcpy(bcm_name, argv[2]);
			nvm_save();
			bcm_on_req_name();
		}
		else {
			printf("<+0, %s\n", bcm_name);
			return 0;
		}
		break;

	case CMD_TEST:
		sys_verify(argc > 2);
		sys_verify(!xtoi(argv[2], &bcm_sql));
		emsg = CMD_ERR_EXEC;
		sys_verify(!bcm_switch_to_state(BCM_STATE_BUSY));
		break;

	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_bcm = {"bcm", cmd_bcm_func, "bcm debug cmds"};
DECLARE_SHELL_CMD(cmd_bcm)

/**
 * @brief 测试命令处理函数
 * @param argc 参数数量
 * @param argv 参数数组
 * @return 0:成功
 * @details 支持以下命令:
 *   - TEST PASS: 测试通过
 *   - TEST FAIL: 测试失败
 *   - TEST POLL: 查询测试状态
 */
static int cmd_test_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"TEST PASS               test end with ng = 0\n"
		"TEST FAIL               test end with ng = 1\n"
		"TEST POLL               ready for test or not?\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_PASS,
		CMD_FAIL,
		CMD_POLL,
	};

	const char *cmd_list[] = {"PASS", "FAIL", "POLL"};
	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;

	switch(cmd) {
	case CMD_PASS:
		emsg = CMD_ERR_EXEC;
		sys_verify(!bcm_switch_to_state(BCM_STATE_PASS));
		break;
	case CMD_FAIL:
		emsg = CMD_ERR_EXEC;
		sys_verify(!bcm_switch_to_state(BCM_STATE_FAIL));
		break;
	case CMD_POLL:
		printf("<%+d, {'sql': %u}\n",
			bcm_status.test_end ? -1 : 0,
			bcm_sql
		);
		return 0;
	default:
		sys_verify(1 == 0);
	}

	emsg = CMD_ERR_NONE;
error:
	cmd_error(emsg);
}

const cmd_t cmd_test = {"TEST", cmd_test_func, "test i/f cmds"};
DECLARE_SHELL_CMD(cmd_test)
