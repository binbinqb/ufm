#ifndef __SYS_H__
#define __SYS_H__

#include "ulp/config.h"
#include "ulp/sys_time.h"
#include "ulp/console.h"
//typedef int32_t time_t;
#include "shell/ansi.h"

#include <stdio.h>
#include <stdlib.h>

#define sys_malloc malloc
#define sys_free free

#include "ulp_cpu.h"

#ifdef __ICCARM__
#include <intrinsics.h>
#else
#include "intrinsics.h"
#endif

enum {
	SYS_PRIORITY_TOP = 0,
	SYS_PRIORITY_CRITICAL = 1,
	SYS_PRIORITY_NORMAL = 2,
	SYS_PRIORITY_LOW = 3,

	NR_OF_SYS_PRIORITY,
	SYS_PRIORITY_DEF = SYS_PRIORITY_NORMAL,
};

#ifndef CONFIG_SYS_LINE_SIZE
#define CONFIG_SYS_LINE_SIZE 16
#endif
extern char sys_line[CONFIG_SYS_LINE_SIZE];

#if CONFIG_CORE_CM0 == 1
/*cm0 do not support BASEPRI*/
#define sys_protect()      __disable_interrupt()
#define sys_unprotect()    __enable_interrupt()
#define sys_protect_ex(p)  __disable_interrupt()
#else
/*disable priority <= SYS_PRIORITY_CRITICAL
note: do not try to use 0 to disable all interrupt(0 = unprotect)!!!
*/
#define sys_protect()      __set_BASEPRI(SYS_PRIORITY_CRITICAL << 6)
#define sys_unprotect()    __set_BASEPRI(0)
#define sys_protect_ex(p)  __set_BASEPRI((p) << 6)
#endif

void __sys_init(void);
void __sys_tick(void);
void __sys_ready(void);
void __sys_update(void);

void __sys_on_halt(void);
void __sys_on_wake(void);

void sys_init(void);
void sys_update(void);
void sys_reset(void);
void sys_mdelay(int ms);
int sys_uuid(void);
void sys_feed(void); //feed the watchdog

/*callback() will be called after delay_ms*/
int sys_alarm_ex(int delay_ms, const void *callback, const void *callpara);
#define sys_alarm(ms, cb) sys_alarm_ex(ms, (const void *) cb, NULL)
void sys_alarm_cancel(const void *callback);

/*
0->never wakeup, return real ms in sleep state
-1 ->auto decide when to wakeup according to the sys_timer
*/
void sys_halt(int32_t ms_to_wakeup);

/*to restore system tick or clock and etc
in case mcu is waked by irq*/
void sys_wake(void);

/*callback before/after sys_halt*/
void __sys_on_halt(void);
void __sys_on_wake(void);

/*cfg specific low power run mode
0 => full speed run
1 => default low power work mode
2 .. sys dedicated power saving mode
*/
int sys_low_power(int low_power_mode);
int sys_speed(int core_hz);

#if 0 //obsoleted
void sys_on_halt_enter(int ms_to_wakeup); //0->never wakeup
void sys_on_halt_exit(void);
#endif

#if CONFIG_DRIVER_CONSOLE == 1
#define sys_error(...) if(console_get(NULL)) do {\
	printf(ANSI_FONT_RED); \
	printf(__VA_ARGS__); \
	printf(ANSI_FONT_DEF); \
} while(0)

#define sys_info(...) if(console_get(NULL)) do {\
	printf(ANSI_FONT_GREEN); \
	printf(__VA_ARGS__); \
	printf(ANSI_FONT_DEF); \
} while(0)
#else
#define sys_error(...)
#define sys_info(...)
#endif

#ifndef assert
#define assert(x) do { \
	if(!(x)) { \
		sys_error("assert fault at %s, line %d of %s\n", \
			__FUNCTION__, __LINE__, __FILE__); \
		while(1); \
	} \
} while(0)
#endif

#ifndef CONFIG_DEBUG
#define CONFIG_DEBUG 1
#endif

#if CONFIG_DEBUG == 1
#define sys_assert(x) assert(x)
#else
#define sys_assert(x)
#endif

#define sys_verify(x)	do {if(!(x)) goto error;} while(0)
#define sys_verify_ex(xxx, e) do { \
	if(!(xxx)) { \
		ecode = e; \
		goto error; \
	} \
} while(0)

extern int sys_ecode;
extern const char *sys_emsg;

typedef struct {
	int ecode;
	const char *emsg;
} sys_emsg_t;

//note: last ecode of emsg_list must equal to 0
extern const sys_emsg_t sys_emsg_list[];

/*translate ecode to emsg according to sys_emsg_list[]*/
const char *sys_translate(int ecode);

//common api for resource allocation, such as: DMA
void sys_resource_register(const char *name, int nr_of_ch);
int sys_resource_malloc(const char *name, const char *requester);
void sys_resource_free(const char *name, int ch);

int __sys_mem_detect(uint32_t addr); //return 0 if passed
int sys_mem_detect_size(uint32_t addr, uint32_t step_size);
#endif
