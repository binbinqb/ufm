#ifndef CVM0146_BOARD_CFG_H
#define CVM0146_BOARD_CFG_H

/* ADC 参考电压跟随 VDDA。跳线切到 3.3 V 时同步修改。 */
#define EVB_ADC_VREF 5.0f

int board_adc0_init(void);
int board_adc1_init(void);
int evb_can_init(void);

#endif
