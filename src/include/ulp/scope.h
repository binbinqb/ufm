/*
*	miaofng@2023-03-13 virtual scope driver based on adc_cmd
*/
#ifndef __ADC_SCOPE_H__
#define __ADC_SCOPE_H__

#define SCOPE_DEPTH_DEF 100

typedef struct {
	uint16_t depth;
	uint16_t dtms; //sample interval
} scope_config_t;

enum {
	SCOPE_DEPTH,
	SCOPE_DTMS, //sample interval
	SCOPE_PROP_NR,
};

#define SCOPE_PROP_NAMES { \
	"depth", \
	"dtms", \
}

int scope_prop_get(int prop, ...);
int scope_prop_set(int prop, ...);

int scope_init(void);
int scope_probe(const char *signal);

int scope_start(void);
int scope_stop(void);
int scope_is_busy(void);

#endif /*__ADC_SCOPE_H__*/

