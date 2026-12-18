/*
* 	miaofng@2019-08-17 initial version
*/

#include "ulp/sys.h"
#include "stack.h"
#include <string.h>
#include <stdlib.h>

void stack_init(stack_t *stack)
{
	memset(stack, 0x00, sizeof(stack_t));
	stack->sz = HPBASE_NCID;
	stack->sp = 0;
}

int stack_push(stack_t *stack, uint8_t data)
{
	int overflow = (stack->sp == stack->sz) ? 1 : 0;
	if(!overflow) {
		stack->mem[stack->sp] = data;
		stack->sp ++;
	}
	return overflow;
}

int stack_pop(stack_t *stack, uint8_t *data)
{
	int underflow = (stack->sp == 0) ? 1 : 0;
	if(!underflow) {
		stack->sp --;
		*data = stack->mem[stack->sp];
		stack->mem[stack->sp] = 0;
	}
	return underflow;
}
