/* irm.h
*	miaofng@2021-07-04 initial version
*	miaofng@2023-02-05 copied from irt project
*/
#ifndef __IRM_H__
#define __IRM_H__

typedef struct {
	int16_t *data;
	uint8_t nrow;
	uint8_t ncol;
	uint16_t crc;

	uint16_t size; //=nrow * ncol
	uint16_t fill; //fill index
} irm_matrix_t;

extern irm_matrix_t *irm_matrix;
void irm_init(void);
int irm_new(const irt_instr_t *instr);
int irm_add(const irt_instr_t *instr);
int irm_sel(const irt_instr_t *instr);

#endif /*__IRM_H__*/
