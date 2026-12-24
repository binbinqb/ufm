#ifndef CVM0146_BOARD_CFG_H
#define CVM0146_BOARD_CFG_H

/* ADC 参考电压跟随 VDDA。跳线切到 3.3 V 时同步修改。 */
#define EVB_ADC_VREF 5.0f

int board_adc0_init(void);
int board_adc1_init(void);
/**
 * @brief Start compiled CAN ports before product communication takes ownership.
 * @param[in] required_ports Bit n requires hardware channel n, including if not built.
 * @return Zero if all required ports started, or -1 if any is unavailable.
 */
int evb_can_init(unsigned required_ports);

#endif
