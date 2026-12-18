/*
 * 	miaofng@2022/10/05 initial version
 */

#ifndef __ULP_DDS_H__
#define __ULP_DDS_H__

//#define ARM_MATH_CM4
//#include <arm_math.h>
#include "linux/list.h"
#include <stdint.h>

typedef int16_t q15_t;

typedef enum {
	DDS_SIN,
	DDS_PWM,
} dds_wavform_t;

typedef enum {
	DDS_VREF,
	DDS_GAIN,                 //hw gain, caused by opa or res divider
	DDS_VAMP,                 //to avoid confuse, its a peak to peak value
	DDS_VOFS,
	DDS_DUTY,                 //range [0, 1], only for pwm

	DDS_FS,                    //sample freq
	DDS_FO,                   //output freq(unit: hz, float)
} dds_play_option_t;

typedef struct {
	int16_t points;           //max 32768, must be 2^N
	uint8_t log2_points;      //=log2(points)
	uint8_t bits_per_sample;  //dac resolution at most 16bits
	uint8_t wav_type;

	//play options
	float fs;                 //unit: hz, sample freq
	float fo;                 //unit: hz, output freq

	float gain;               //external opa gain
	float vref;               //unit: v, dac vref
	float vamp;               //unit: v, peak-to-peak of output
	float vofs;               //unit: v, dc offset(y = amp * x + ofs)
	float duty;               //only for PWM, range[0, 1]

	uint32_t play_nts;
	uint16_t play_idx;        //last idx of waveform loopup table
	q15_t *wav;

	//for cmd 'dds' to manage multiple dds channels
	const char *name;         //default = "CH0"
	struct list_head list;
} dds_t;

/* dynamic allocate the dds_t and memory to store waveform
points - unit: points, nr of waveform samples of a full signal period(must be 2^N)
bits   - unit: bits, dac resolution
fs     - unit: Hz, sample freq(= 1/dac_update_period)
*/
dds_t* dds_init(int points, int bits, const char *name);

/*fill the waveform memory will the specified waveform type*/
int dds_generate(dds_t *dds, dds_wavform_t wav, ...);

/*
dds_play_option(dds, DDS_VREF, 2.5)
dds_play_option(dds, DDS_VAMP, 0.15)
dds_play_option(dds, DDS_VPP , 0.30)
dds_play_option(dds, DDS_VOFS, 0.1)
dds_play_option(dds, DDS_FREQ, 100.0)
*/
int dds_play_option(dds_t *dds, dds_play_option_t option, ...);

/* get the waveform data from waveform memory
hz      - unit: hz, output signal frequency
data    - to recv the waveform data, most of the time is a block of dma memory
nsample - nr of samples to recv
return 0 in case no problem
*/
int dds_play(dds_t *dds, uint16_t *data, int nsample);

#endif /*__ULP_DDS_H__*/
