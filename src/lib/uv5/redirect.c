#include <stdio.h>
#include <rt_misc.h>
#include "ulp/console.h"

#if defined(__clang__)
__asm(".global __use_no_semihosting");
#else
#pragma import(__use_no_semihosting)

struct __FILE { int handle;} ;
#endif

FILE __stdout;
FILE __stdin;
FILE __stderr;

int fputc(int ch, FILE *f)
{
	if (console_putchar(ch) != 0) {
		return EOF;
	}
	return ch;
}

int fgetc(FILE *f)
{
	int ch = console_getchar();
	return ch;
}

int ferror(FILE *f)
{
	return EOF;
}

/*
The default implementation of this function uses semihosting.
You can redefine this function, or __raise(), even if there is
no other input/output. For example, it might write an error
message to a log kept in nonvolatile memory.
*/
void _ttywrch(int ch)
{
}

/*
This function must not return. You can intercept application exit
at a higher level by either: Implementing the C library function
exit() as part of your application. You lose atexit() processing
and library shutdown if you do this. Implementing the function
__rt_exit(int n) as part of your application. You lose library
shutdown if you do this, but atexit() processing is still performed
when exit() is called or main() returns.
*/
void _sys_exit(int return_code)
{
	while(1);
}
