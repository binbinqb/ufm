/**
 *  \file test.c
 *  \brief Brief description
 */

#include "ulp/sys.h"
#include "shell/cmd.h"
#include <intrinsics.h>
#include "ulp/led.h"
#include "ulp/sys.h"
#include "ulp/gpio.h"
#include "ulp/pwm.h"
#include "ulp/adc.h"
#include "ulp/nvm.h"

#if CONFIG_BOARD_ERP > 3605
#include "ulp/spi.h"
#include "ulp/ws2812.h"
#define charger_spi_led (&spi0)
GPIO_DECLARE_AF6(GPIO_PP0, PA12, MOSI_WS2812) //TIM0_CHA
#endif

#define ARM_MATH_CM0PLUS 1
#include <arm_math.h>

/*main buck:
- vref@RT8110=0.8v r45=4k7(vfb_up), r71=4k7(vfb_dn)
- r63=470R(IRsense), r43=470k, r56=100k(PWM up and dn)
*/
#define VOUT_I2V(i) (((i) + 0.8/4.7e3) * 4.7e3 + 0.8)
#define VOUT_V2I(v) (((v) - 0.8)/4.7e3 - 0.8/4.7e3)
#define VOUT_D2I(d) (((d) * 3.3 * 100e3/(470e3+100e3)) / 470)
#define VOUT_I2D(i) ((i) * 470 / (3.3 * 100e3/(470e3+100e3)))
#define VOUT_D2V(d) VOUT_I2V(VOUT_D2I(d))
#define VOUT_V2D(v) VOUT_I2D(VOUT_V2I(v))
#define VOUT_MIN VOUT_D2V(0.0)
#define VOUT_MAX VOUT_D2V(1.0)

#define VOUT_Gvfbp (1.0/3)
#define VOUT_Gvfbn (1.0)
#define VOUT_Gvfb  (1.0/3) //U5B

/* eload #A/#B:
- R9=0.01R(IRsense), R59=10K, R58=330K
*/
#if CONFIG_BOARD_ERP == 3605
#define IELD_Gifb (0.005*(330e3+10e3)/10e3)
#else
#define IELD_Gifb (0.005*(330e3/10e3))
#endif
#define IELD_I2V(i) ((i)*IELD_Gifb)
#define IELD_V2I(v) ((v)/IELD_Gifb)
#define IELD_I2D(i) (IELD_I2V(i)/3.3)
#define IELD_D2I(d) (IELD_V2I((d)*3.3))
#define IELD_MIN 0.0f
#define IELD_MAX IELD_D2I(1.0) //max: 9.705A@100%

typedef enum {
	MODE_INIT,
	MODE_MANU, //for manual debug
	MODE_WAIT, //wait for battery
	MODE_TEST, //test battery performance
	MODE_BUSY, //charging is busy
	MODE_FULL, //charging finished, fixed charger voltage mode
} charger_mode_t;

const char *charger_mode_names[] = {
	"INIT",
	"MANU",
	"WAIT",
	"TEST",
	"BUSY",
	"FULL",
};

typedef enum {
	ERR_BAT  = 0x1F, //1 1111
	ERR_BUCK = 0x17, //1 0111
} charger_ecode_t;

typedef union {
	struct {
		uint8_t vpwr;
		uint8_t ield;
		uint8_t vpid;
		uint8_t ipid;
	};
	int32_t value;
} charger_debug_t;

static charger_mode_t charger_mode = MODE_INIT;
static charger_debug_t charger_debug = {.value = 0};

//config by user
static float charger_ichg = -1.0; //audo mode forced charger current(for debug)
static float battery_imax __nvm; //max battery current, which sets max charge current
static float battery_vmax __nvm; //max battery voltage, full when bigger than it
static float battery_rmax __nvm; //max battery resistence, unit: Ohm
static float charger_veld __nvm;
static float charger_lumi __nvm; //brightness of led
static int charger_tlim __nvm;
#define CHARGER_TEST_MS (2*60*1000) //test period when charging

//current charger output
static float charger_vpwr; //current main buck voltage
static float charger_ield; //current eload current

//measured by adc
static float measure_ield; //calculated through IFB
static float measure_veld; //calculated through VFB-
static float measure_vpwr; //calculated through VFB+
static float measure_vout; //calculated through VFB
static int measure_tmos;
static int measure_teld;

//calculated by algo
static float measure_ebat; //battery electromotive force
static float measure_rbat; //battery line resistence

//used when charger is busy
static time_t charger_timer_bat; //for battery status update
static time_t charger_timer_pid; //for pid error correction
static arm_pid_instance_f32 charger_vpid; //pid for veload
static arm_pid_instance_f32 charger_ipid; //pid for charge current ctrl
static int charger_tlim_now;

static void charger_switch(charger_mode_t mode_new);

GPIO_DECLARE(GPIO_PP0, PA08, VBAT_OFF)
GPIO_DECLARE(GPIO_IPU, PB01, VBAT_DET) //1->battery exist
GPIO_DECLARE_INV(GPIO_PP0, PC15, LED_G)
GPIO_DECLARE_INV(GPIO_PP0, PC14, LED_R)

//PWM
#if CONFIG_BOARD_ERP == 3605
GPIO_DECLARE_AF3(GPIO_PP0, PB07, IPWM#A) //TIM2_CHB
GPIO_DECLARE_AF4(GPIO_PP0, PB06, IPWM#B) //TIM0_CHA
GPIO_DECLARE_AF2(GPIO_PP0, PB03, VPWM) //TIM0_CHB
static const pwm_bus_t *charger_ipwm_a = &pwm22;
static const pwm_bus_t *charger_ipwm_b = &pwm01;
static const pwm_bus_t *charger_vpwm = &pwm02;
#else
GPIO_DECLARE_AF3(GPIO_PP0, PB07, ZPWM) //TIM2_CHB
GPIO_DECLARE_AF4(GPIO_PP0, PB06, IPWM) //TIM0_CHA
GPIO_DECLARE_AF2(GPIO_PP0, PB03, VPWM) //TIM0_CHB
static const pwm_bus_t *charger_zpwm = &pwm22;
static const pwm_bus_t *charger_ipwm = &pwm01;
static const pwm_bus_t *charger_vpwm = &pwm02;
#endif

//AIN
#if CONFIG_BOARD_ERP == 3605
GPIO_DECLARE(GPIO_AIN, PA02, RT_MOS)
GPIO_DECLARE(GPIO_AIN, PA04, IFB#A)
GPIO_DECLARE(GPIO_AIN, PA05, IFB)
GPIO_DECLARE(GPIO_AIN, PA06, VFB)
GPIO_DECLARE(GPIO_AIN, PA07, VFB-)
GPIO_DECLARE(GPIO_AIN, PB00, VFB+)
GPIO_DECLARE(GPIO_AIN, PB11, RT_ELD)
static const adc_t *charger_adc = &adc0;
const adc_ch_t charger_adlist[] = {
	{.ainx = AIN02, .name = "RT_MOS"},
	{.ainx = AIN04, .name = "IFB#A"},
	{.ainx = AIN05, .name = "IFB"},
	{.ainx = AIN06, .name = "VFB"},
	{.ainx = AIN07, .name = "VFB-"},
	{.ainx = AIN08, .name = "VFB+"},
	{.ainx = AIN18, .name = "RT_ELD"},
};
#else
GPIO_DECLARE(GPIO_AIN, PA02, RT_MOS)
GPIO_DECLARE(GPIO_AIN, PA04, IFB)
GPIO_DECLARE(GPIO_AIN, PA05, VFB)
GPIO_DECLARE(GPIO_AIN, PA06, VFB-)
GPIO_DECLARE(GPIO_AIN, PA07, VFB+)
GPIO_DECLARE(GPIO_AIN, PB00, VFBK)
GPIO_DECLARE(GPIO_AIN, PB11, RT_ELD)
static const adc_t *charger_adc = &adc0;
const adc_ch_t charger_adlist[] = {
	{.ainx = AIN02, .name = "RT_MOS"},
	{.ainx = AIN04, .name = "IFB"},
	{.ainx = AIN05, .name = "VFB"},
	{.ainx = AIN06, .name = "VFB-"},
	{.ainx = AIN07, .name = "VFB+"},
	{.ainx = AIN08, .name = "VFBK"},
	{.ainx = AIN18, .name = "RT_ELD"},
};
#endif

int ohm_to_centgrade(int ohm)
{
	static const int rt_ohms[] = {
		345275, //-40℃

		322791, 301925, 282549, 264549, 247816,
		232254, 217774, 204292, 191735, 180032, //-30℃
		169120, 158941, 149441, 140571, 132284,
		124522, 117266, 110480, 104130,  98185, //-20℃

		92618, 87402, 82513, 77927, 73626,
		69588, 65797, 62237, 58890, 55744, //-10℃
		52786, 50002, 47382, 44916, 42592,
		40400, 38333, 36385, 34548, 32814, //0℃
		31179, 29636, 28178, 26800, 25497,
		24263, 23096, 21992, 20947, 19958, //10℃
		19022, 18135, 17294, 16498, 15742,
		15025, 14345, 13699, 13086, 12504, //20℃
		11951, 11426, 10926, 10452, 10000, //25℃

		9570, 9162, 8773, 8402, 8049, //30℃
		7713, 7393, 7088, 6797, 6520,
		6255, 6003, 5762, 5532, 5313, //40℃
		5103, 4903, 4711, 4529, 4354,
		4187, 4027, 3874, 3728, 3588, //50℃
		3454, 3326, 3203, 3086, 2973,
		2865, 2761, 2662, 2567, 2476, //60℃
		2388, 2304, 2224, 2146, 2072,
		2001, 1932, 1866, 1803, 1742, //70℃
		1684, 1628, 1574, 1522, 1472,
		1424, 1378, 1333, 1290, 1249, //80℃
		1209, 1171, 1134, 1099, 1065,
		1032, 1000,  969,  940,  911, //90℃

		884, 857, 831, 807, 783,
		760, 738, 716, 695, 675, //100℃
		656, 637, 619, 602, 585,
		569, 553, 538, 523, 508, //110℃
		495, 481, 468, 456, 443,
		432, 420, 409, 399, 388, //120℃
		378, 368, 359, 350, 341, //125℃
	};

	int l = 0;
	int r = sizeof(rt_ohms) / sizeof(rt_ohms[0]) - 1;
	int m;
	while(r - l > 1) {
		m = (l + r) >> 1;
		if(ohm <= rt_ohms[m]) l = m;
		else r = m;
	}

	return (-40 + l);
}

const adc_cfg_t charger_adcfg = {
	.vref = 2.500,
	.ibuf = 1,
	.nr_of_ch = sizeof(charger_adlist) / sizeof(charger_adlist[0]),
	.ch_list = charger_adlist,
};

#if CONFIG_BOARD_ERP == 3605
GPIO_DECLARE_INV(GPIO_PP0, PA12, LED_0)
GPIO_DECLARE_INV(GPIO_PP0, PA15, LED_1)
GPIO_DECLARE_INV(GPIO_PP0, PD03, LED_2) //BOOT0
GPIO_DECLARE_INV(GPIO_PP0, PB04, LED_3)
GPIO_DECLARE_INV(GPIO_PP0, PB05, LED_4)

void led_hwSetStatus(led_t led, led_status_t status)
{
	const char *gpio_name = NULL;
	const char *gpio_name_list[] = {
		"LED_0",
		"LED_1",
		"LED_2",
		"LED_3",
		"LED_4",
	};

	switch(led) {
	case LED_SYS:
		gpio_name = "LED_G";
		break;
	case LED_ERR:
		gpio_name = "LED_R";
		break;
	default:
		sys_verify((led >= LED_0) && (led <= LED_4));
		gpio_name = gpio_name_list[led - LED_0];
	}

error:
	if(gpio_name != NULL) {
		gpio_set(gpio_name, status ? 1 : 0);
	}
}
#else

static int32_t charger_led_color;
static int32_t charger_leds[5];
static time_t charger_led_timer = 0;

void led_color(int32_t rgb)
{
	float lumi = charger_lumi > 0 ? charger_lumi : -charger_lumi;
	charger_led_color = WS2812_RGB_TO_GRB(rgb, lumi);
	for(int i = 0; i < 5; i ++) {
		led_t ledx = (led_t)(LED_0 + i);
		led_off(ledx);
	}
}

void led_hwSetStatus(led_t led, led_status_t status)
{
	switch(led) {
	case LED_SYS:
		gpio_set("LED_G", status ? 1 : 0);
		break;
	case LED_ERR:
		gpio_set("LED_R", status ? 1 : 0);
		break;
	default:
		if((led >= LED_0) && (led <= LED_4)) {
			if(charger_lumi > 0) {
				charger_leds[4 - (led - LED_0)] = status ? charger_led_color : 0;
			}
			else {
				charger_leds[led - LED_0] = status ? charger_led_color : 0;
			}
		}
	}
}
#endif

static void charger_update_on_idle(void)
{
	static int color = LED_COLOR_WH;
	static uint8_t idx = 0;
	static time_t timer = 0;
	if((timer != 0) && (time_left(timer) > 0))
		return;

	led_color(color);
	for(int i = 0; i < 5; i ++) {
		led_t ledx = (led_t)(LED_0 + i);
		if(i == idx) led_on(ledx);
		else led_off(ledx);
	}

	timer = time_get(200);
	idx = idx + 1;
	if(idx == 10) {
		idx = 0;
#if 0
		switch(color) {
		case LED_COLOR_RD:
			color = LED_COLOR_GN;
			break;
		case LED_COLOR_GN:
			color = LED_COLOR_BU;
			break;
		default:
			color = LED_COLOR_RD;
		}
#endif
	}

#if CONFIG_BOARD_ERP > 3605
	ws2812_show(charger_spi_led, charger_leds, 5);
	charger_led_timer = time_get(100);
#endif
}

static void charger_led_show_full(void)
{
	led_color(LED_COLOR_GN);
	for(int i = 0; i < 5; i ++) {
		led_t ledx = (led_t)(LED_0 + i);
		led_on(ledx);
	}

#if CONFIG_BOARD_ERP > 3605
	ws2812_show(charger_spi_led, charger_leds, 5);
	charger_led_timer = time_get(100);
#endif
}

static void charger_led_show_fail(int ecode)
{
	led_color(LED_COLOR_RD);
	for(int i = 0; i < 5; i ++) {
		led_t ledx = (led_t)(LED_0 + i);
		if(ecode & (1 << i)) led_on(ledx);
		else led_off(ledx);
	}

#if CONFIG_BOARD_ERP > 3605
	ws2812_show(charger_spi_led, charger_leds, 5);
	charger_led_timer = time_get(100);
#endif
}

static void charger_led_show_busy(float ebat)
{
	static const float vth_list[] = {0.0, 2.8, 3.0, 3.2, 3.4, 5.0};
	/*
	led0: >=vmax-1.0(2.65V@3.65)
	led1: >=vmax-0.8(2.85V@3.65)
	led2: >=vmax-0.6(3.05V@3.65)
	led3: >=vmax-0.4(3.25V@3.65)
	led4: >=vmax-0.2(3.45V@3.65)
	*/
	float vmin, vmax;
	led_color(LED_COLOR_BU);
	for(int i = 0; i < 5; i ++) {
		led_t ledx = (led_t)(LED_0 + i);
		if(ebat < 0.01) {
			//vbat test process begain ...
			led_on(ledx);
			continue;
		}
		else {
			#if 0
			vmin = (ledx == LED_0) ? 0 : (battery_vmax - 0.2*(5 - i));
			vmax = vmin + ((ledx == LED_4) ? 1.0 : 0.2);
			#else
			vmin = vth_list[i];
			vmax = vth_list[i + 1];
			#endif

			if(ebat > vmax) led_on(ledx);
			else {
				if(ebat > vmin) led_flash(ledx);
				else led_off(ledx);
			}
		}
	}

#if CONFIG_BOARD_ERP > 3605
	ws2812_show(charger_spi_led, charger_leds, 5);
	charger_led_timer = time_get(100);
#endif
}

static void charger_measure(void)
{
	float vfbp = charger_adc->read("VFB+");
	measure_vpwr = vfbp * (1.0 / VOUT_Gvfbp);
	float vfbn = charger_adc->read("VFB-");
	measure_veld = vfbn * (1.0 / VOUT_Gvfbn);
	float vifb = charger_adc->read("IFB");
	measure_ield = IELD_V2I(vifb);
	float vfb = charger_adc->read("VFB");
	measure_vout = vfb * (1.0 / VOUT_Gvfb);

	float vadc = charger_adc->read("RT_MOS");
	float rohm = (3.3 / (vadc + 0.001) - 1) * 2000;
	measure_tmos = ohm_to_centgrade((int) rohm);

	vadc = charger_adc->read("RT_ELD");
	rohm = (3.3 / (vadc + 0.001) - 1) * 2000;
	measure_teld = ohm_to_centgrade((int) rohm);
}

static float charger_vset(float vout)
{
	float duty = VOUT_V2D(vout);
	int dpwm = (int)(duty * 1000);
	dpwm = (dpwm > 999) ? 999 : dpwm;
	dpwm = (dpwm < 0) ? 0 : dpwm;
	duty = dpwm / 1000.0;

	charger_vpwm->set(dpwm);
	charger_vpwr = VOUT_D2V(duty);
	if(charger_debug.vpwr) printf(
		"%08d: vset >>> %.3fV(%.3fV)\n",
		time_get(0),
		charger_vpwr,
		vout
	);
	return duty;
}

static float charger_iset(float iout)
{
	float duty = IELD_I2D(iout);

	//USE CH#B
	int dpwm = (int)(duty * 1000);
	dpwm = (dpwm > 999) ? 999 : dpwm;
	dpwm = (dpwm < 0) ? 0 : dpwm;
	duty = dpwm / 1000.0;

#if CONFIG_BOARD_ERP == 3605
	charger_ipwm_a->set(0);//(int)(duty * 1000));
	charger_ipwm_b->set(dpwm);
#else
	charger_ipwm->set(dpwm);
#endif
	charger_ield = IELD_D2I(duty);
	if(charger_debug.ield) printf(
		"%08d: iset >>> %.3fA(%.3fA)\n",
		time_get(0),
		charger_ield,
		iout
	);
	return duty;
}

/*
input: none
output:
measure_ebat, typically 3.357 V
measure_rbat, typically 0.047 R(0.094V@2.000A)
note:
charger must at MODE_TEST!!!
*/
void battery_measure(void)
{
	sys_assert(charger_mode == MODE_TEST);

	//step 1: test battery open-load voltage
	charger_iset(0.0);
	charger_vset(battery_vmax + charger_veld + 0.5);
	sys_mdelay(100);
	for(int i = 0; i < 32; i ++) {
		sys_mdelay(10);
		charger_measure();
		if(shell_is_muted(NULL)) printf("%02d: vbat = %.3f V\n", i, measure_vout);
		measure_ebat = (i * measure_ebat + measure_vout) / (i + 1);
	}

	//step 2: test battery line resistence
	float ield_test = 2.0;
	float vbat_avg = 0, ield_avg = 0;
	charger_vset(measure_ebat + charger_veld + ield_test * battery_rmax + 0.5);
	charger_iset(ield_test);
	sys_mdelay(100);
	for(int i = 0; i < 32; i ++) {
		sys_mdelay(10);
		charger_measure();
		vbat_avg = (i * vbat_avg + measure_vout) / (i + 1);
		ield_avg = (i * ield_avg + measure_ield) / (i + 1);
		if(shell_is_muted(NULL)) printf("%02d: vbat = %.3f V, ield = %.3f A\n", i, measure_vout, measure_ield);
	}
	measure_rbat = (vbat_avg - measure_ebat) / ield_avg;
	if(shell_is_muted(NULL)) printf("charger: ebat = %.3f V\n", measure_ebat);
	if(shell_is_muted(NULL)) printf("charger: rbat = %.3f R(%.3fV@%.3fA)\n",
		measure_rbat,
		vbat_avg - measure_ebat,
		ield_avg
	);

	//measure finished, reset to default
	charger_iset(0);
	charger_vset(battery_vmax + charger_veld);
}

void charger_init(void)
{
#if CONFIG_BOARD_ERP > 3605
	ws2812_debug = charger_spi_led;
	ws2812_init(ws2812_debug);
#endif

	const pwm_cfg_t cfg = {.hz = 100000, .fs = 1000};
	charger_vpwm->init(&cfg);

#if CONFIG_BOARD_ERP == 3605
	charger_ipwm_a->init(&cfg);
	charger_ipwm_b->init(&cfg);
#else
	charger_ipwm->init(&cfg);
	charger_zpwm->init(&cfg);
	charger_zpwm->set(200);
#endif

	adc_cmd = charger_adc;
	charger_adc->init(&charger_adcfg);

	if(nvm_is_null()) {
		battery_imax = 8.0;
		battery_vmax = 3.50;
		battery_rmax = 0.20; //200mR, include contact resistence
		charger_veld = 0.20;
		charger_tlim = 60;
		charger_lumi = -0.8;
	}

	printf("charger_vmin = %6.3f V\n", VOUT_MIN);
	printf("charger_vmax = %6.3f V\n", VOUT_MAX);
	printf("charger_imin = %6.3f A\n", IELD_MIN);
	printf("charger_imax = %6.3f A\n", IELD_MAX);
	printf("charger_veld = %6.3f V*\n", charger_veld);
	printf("battery_vmax = %6.3f V*\n", battery_vmax);
	printf("battery_imax = %6.3f A*\n", battery_imax);
	printf("battery_rmax = %6.3f R*\n", battery_rmax);

	charger_vpid.Kp = 1.5;
	charger_vpid.Ki = 0.3;
	charger_vpid.Kd = 0;
	charger_vset(battery_vmax);
	charger_iset(1.0);
	charger_switch(MODE_WAIT);
}

void charger_update_on_busy(void)
{
	if(time_left(charger_timer_pid) > 0)
		return;

	charger_timer_pid = time_get(10);
	float errv = charger_veld - measure_veld;
	float vpwr = arm_pid_f32(&charger_vpid, errv);
	float vmin = measure_ebat + 0.2;
	vpwr = vpwr > vmin ? vpwr : vmin;
	charger_vset(vpwr);

	if(charger_debug.vpid) {
		printf("%08d: veld = %.3fV -> vpwr = %.3fV\n",
			time_get(0),
			measure_veld,
			charger_vpwr
		);
	}

	//forced charge current mode? for debug purpose
	if(charger_ichg >= 0) {
		charger_iset(charger_ichg);
		return;
	}

	float ichg = battery_imax;
	ichg = (ichg > 12.0) ? 12.0 : ichg; //limited by charger hardware
	ichg = (measure_ebat < 2.5) ? 3.0 : ichg; //limited by too low battery voltage

	/* limited by too hot
	<+0, {'veld': 0.228, 'ield': 0.037, 'vpwr': 3.842, 'vout': 3.627, 'Teld': 25, 'Tmos': 25} @idle
	*/
	if((measure_teld > charger_tlim_now) || (measure_tmos > charger_tlim_now)) {
		//over temperature? threshold = low_limit
		charger_tlim_now = charger_tlim - 2;
		ichg /= 2;
	}
	else {
		charger_tlim_now = charger_tlim + 2;
	}

	charger_iset(ichg);
}

static void charger_switch(charger_mode_t mode_new)
{
	if(charger_mode == mode_new)
		return;

	switch(mode_new) {
	case MODE_TEST:
		charger_led_show_fail(0x1F); //all red on
		break;
	case MODE_BUSY:
		charger_led_show_busy(measure_ebat);
		charger_timer_bat = time_get(CHARGER_TEST_MS);
		charger_timer_pid = time_get(100);
		arm_pid_init_f32(&charger_vpid, 1);
		arm_pid_init_f32(&charger_ipid, 1);
		charger_tlim_now = charger_tlim;
		break;
	case MODE_FULL:
		charger_led_show_full();
		break;
	default:
		break;
	}

	//new mode always run from default state
	if(mode_new == MODE_FULL) {
		charger_iset(0.010);
		charger_vset(battery_vmax + charger_veld);
	}
	else {
		charger_iset(0);
		charger_vset(battery_vmax + charger_veld);
	}

	//print the status
	if(shell_is_muted(NULL)) {
		printf("charger: MODE '%s' >>> '%s'\n",
			charger_mode_names[charger_mode],
			charger_mode_names[mode_new]
		);
	}
	charger_mode = mode_new;
}

void charger_update(void)
{
	charger_measure();
#if CONFIG_BOARD_ERP > 3605
	if((charger_led_timer == 0) || (time_left(charger_led_timer) < 0)) {
		charger_led_timer = time_get(100);
		ws2812_show(charger_spi_led, charger_leds, 5);
	}
#endif

	int battery_is_detected = gpio_get("VBAT_DET");
	if(!battery_is_detected) {
		if(charger_mode != MODE_MANU) {
			charger_switch(MODE_WAIT);
		}
	}

	switch(charger_mode) {
	case MODE_WAIT:
		charger_update_on_idle();
		if(battery_is_detected) {
			charger_switch(MODE_TEST);
		}
		break;
	case MODE_TEST:
		battery_measure();
		if((measure_rbat >= 0.02) && (measure_rbat <= battery_rmax)) {
			//battery connection is good
			if(measure_ebat >= battery_vmax) charger_switch(MODE_FULL);
			else charger_switch(MODE_BUSY);
		}
		else {
			if(shell_is_muted(NULL)) {
				sys_error("rbat abnormal, retry ...\n");
			}

			//RT8110 protection???
			gpio_set("VBAT_OFF", 1);
			sys_mdelay(100);
			gpio_set("VBAT_OFF", 0);
		}
		break;
	case MODE_BUSY:
		charger_update_on_busy();
		if(time_left(charger_timer_bat) < 0) {
			charger_switch(MODE_TEST);
		}
		break;
	default:
		break;
	}
}

void main(void)
{
	sys_init();
	shell_mute(NULL);
	/* enable irq asap
	to avoid pwm stopped when charger_init,
	or system behaves abnormal when single step
	*/
	__enable_interrupt();
	charger_init();
	led_off(LED_SYS);
	while(1) {
		sys_update();
		charger_update();
	}
}

static int cmd_battery_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"battery info              print battery related info\n"
		"battery vmax 3.60         battery max voltage, range: 1V6~7V3\n"
		"battery imax 10.0         battery max current, range: 0A0~12A\n"
		"battery rmax 0.02         battery max resistence, 0.020ohm.typ\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_VMAX, //battery max voltage
		CMD_IMAX, //battery max current
		CMD_RMAX, //battery max resistence
	};

	const char *cmd_list[] = {
		"info",
		"vmax",
		"imax",
		"rmax"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	float val;

	switch(cmd) {
	case CMD_INFO:
		printf("<%+d, {'vmax': %.3f, 'imax': %.3f, 'rmax': %.3f, 'ebat': %.3f, 'rbat': %.3f}\n",
			0,
			battery_vmax,
			battery_imax,
			battery_rmax,
			measure_ebat,
			measure_rbat
		);
		return 0;
	case CMD_VMAX:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= 3.2) && (val <= 3.7));
			battery_vmax = val;
		}
		printf("<+%.3f, VMAX(unit: V)\n",
			battery_vmax
		);
		return 0;
	case CMD_IMAX:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= IELD_MIN) && (val <= IELD_MAX));
			battery_imax = val;
		}
		printf("<+%.3f, IMAX(unit: A)\n",
			battery_imax
		);
		return 0;
	case CMD_RMAX:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= 0) && (val <= 1.0));
			battery_rmax = val;
		}
		printf("<+%.3f, RMAX(unit: R)\n",
			battery_rmax
		);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_battery = {"battery", cmd_battery_func, "battery cmds"};
DECLARE_SHELL_CMD(cmd_battery)

static int cmd_charger_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"charger info              get charger status info in realtime\n"
		"charger veld              config auto-mode eload voltage\n"
		"charger tlim 45           config auto-mode temperature limit\n"
		"charger lumi -0.8         config led luminance, +/- control order\n"
		"charger ichg              debug: config auto-mode forced charge current\n"
		"charger vset 3.2 [iset]   debug: manual set voltage, range: 1V6~7V3\n"
		"charger iset 1.0          debug: manual set current, range: 0A0~11A\n"
	};

	if(argc == 1) {
		printf("%s", usage);
		return 0;
	}

	enum {
		CMD_INFO,
		CMD_VELD,
		CMD_TLIM,
		CMD_LUMI,
		CMD_ICHG, //debug: auto mode force charge current
		CMD_VSET, //debug: charger output voltage setting
		CMD_ISET, //debug: charger output current setting
	};

	const char *cmd_list[] = {
		"info",
		"veld",
		"tlim",
		"lumi",
		"ichg",
		"vset",
		"iset"
	};

	int cmd = in_list_str(argv[1], cmd_list, sizeof(cmd_list) / sizeof(cmd_list[0]));
	const char *emsg = CMD_ERR_PARA;
	float val;

	switch(cmd) {
	case CMD_INFO:
		printf("<%+d, {'veld': %.3f, 'ield': %.3f, 'vpwr': %.3f, 'vout': %.3f, 'Teld': %d, 'Tmos': %d}\n",
			0,
			measure_veld,
			measure_ield,
			measure_vpwr,
			measure_vout,
			measure_teld,
			measure_tmos
		);
		return 0;
	case CMD_VELD:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= IELD_MIN) && (val <= IELD_MAX));
			charger_veld = val;
		}
		printf("<+%.3f, VELD(unit: V)\n",
			charger_veld
		);
		return 0;
	case CMD_TLIM:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= 0) && (val <= 100));
			charger_tlim = (int) val;
		}
		printf("<%+.3f, TLIM(unit: CEL)\n",
			(float) charger_tlim
		);
		return 0;
	case CMD_LUMI:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= -1.01) && (val <= 1.01));
			charger_lumi = val;
		}
		printf("<%+.3f, LUMI(range: -1.0~1.0)\n",
			charger_lumi
		);
		return 0;
	case CMD_ICHG:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify(val <= IELD_MAX);
			charger_ichg = val;
			//charger_iset(charger_ichg);
			if(charger_mode == MODE_MANU) {
				charger_switch(MODE_WAIT);
			}
		}
		printf("<%+.3f, ICHG(unit: A)\n",
			charger_ichg
		);
		return 0;
	case CMD_VSET:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= VOUT_MIN) && (val <= VOUT_MAX));
			charger_switch(MODE_MANU);
			charger_vset(val);
		}

		if(argc > 3) {
			sys_verify(sscanf(argv[3], "%f", &val) == 1);
			sys_verify((val >= IELD_MIN) && (val <= IELD_MAX));
			charger_switch(MODE_MANU);
			charger_iset(val);
		}

		printf("<+%.3f, VSET{'duty': %.3f, 'vpwm': %.3f}\n",
			charger_vpwr,
			VOUT_V2D(charger_vpwr),
			VOUT_V2D(charger_vpwr) * 3.3 * (100/(100+470))
		);
		return 0;

	case CMD_ISET:
		if(argc > 2) {
			sys_verify(sscanf(argv[2], "%f", &val) == 1);
			sys_verify((val >= IELD_MIN) && (val <= IELD_MAX));
			charger_switch(MODE_MANU);
			charger_iset(val);
		}

		printf("<+%.3f, ISET('duty': %.3f, 'vpwm': %.3f)\n",
			charger_ield,
			IELD_I2D(charger_ield),
			IELD_I2D(charger_ield) * 3.3
		);
		return 0;
	default:
		sys_verify(1 == 0);
		break;
	}

	emsg = CMD_ERR_NONE;

error:
	cmd_error(emsg);
}

const cmd_t cmd_charger = {"charger", cmd_charger_func, "charger cmds"};
DECLARE_SHELL_CMD(cmd_charger)

static int cmd_xpid_func(int argc, char *argv[])
{
	const char *usage = {
		"usage:\n"
		"vpid kp [ki [kd]          print/config veld pid parameters\n"
		"ipid kp [ki [kd]          print/config ichg pid parameters\n"
	};

	const char *emsg = CMD_ERR_PARA;
	float val, kp, ki, kd;
	arm_pid_instance_f32 *xpid = &charger_vpid;
	xpid = argv[0][0] == 'v' ? xpid : &charger_ipid;
	kp = xpid->Kp;
	ki = xpid->Ki;
	kd = xpid->Kd;

	if(argc == 1) {
		printf("%s", usage);
		printf("<+0, %s{'kp': %.3f, 'ki': %.3f, 'kd': %.3f}\n",
			argv[0],
			kp,
			ki,
			kd
		);
		return 0;
	}

	if(argc > 1) {
		sys_verify(sscanf(argv[1], "%f", &val) == 1);
		kp = val;
	}

	if(argc > 2) {
		sys_verify(sscanf(argv[2], "%f", &val) == 1);
		ki = val;
	}

	if(argc > 3) {
		sys_verify(sscanf(argv[3], "%f", &val) == 1);
		kd = val;
	}

	if(argc > 1) {
		xpid->Kp = kp;
		xpid->Ki = ki;
		xpid->Kd = kd;
		arm_pid_init_f32(xpid, 1);
	}

	printf("<+0, %s{'kp': %.3f, 'ki': %.3f, 'kd': %.3f}\n",
		argv[0],
		kp,
		ki,
		kd
	);
	return 0;

error:
	cmd_error(emsg);
}

const cmd_t cmd_vpid = {"vpid", cmd_xpid_func, "vpid cmds"};
DECLARE_SHELL_CMD(cmd_vpid)
const cmd_t cmd_ipid = {"ipid", cmd_xpid_func, "ipid cmds"};
DECLARE_SHELL_CMD(cmd_ipid)
