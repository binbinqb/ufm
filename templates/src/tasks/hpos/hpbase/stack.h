/*
*	miaofng@2019 initial version
*/
#ifndef __HPBASE_STACK_H_
#define __HPBASE_STACK_H_

#include "hpbase.h"
#include <stdint.h>

typedef struct {
	int sp;
	int sz;
	uint8_t mem[HPBASE_NCID];
} stack_t;

void stack_init(stack_t *stack);
int stack_push(stack_t *stack, uint8_t data);
int stack_pop(stack_t *stack, uint8_t *data);

#endif /*__HPBASE_STACK_H_*/

