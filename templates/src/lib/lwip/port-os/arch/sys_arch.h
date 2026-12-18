/*
 * Copyright (c) 2017 Simon Goldschmidt
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice,
 *    this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice,
 *    this list of conditions and the following disclaimer in the documentation
 *    and/or other materials provided with the distribution.
 * 3. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
 * WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
 * SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
 * OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
 * IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
 * OF SUCH DAMAGE.
 *
 * This file is part of the lwIP TCP/IP stack.
 *
 * Author: Simon Goldschmidt
 *
 */
#ifndef __SYS_ARCH_H__
#define __SYS_ARCH_H__

#include "lwip/opt.h"
#include "ulp/os.h"

#if (NO_SYS != 0)
#error "NO_SYS need to be set to 0 to use threaded API"
#endif

#include <tos_k.h>

#ifdef  __cplusplus
extern "C" {
#endif

#define SYS_MBOX_NULL   OS_MBOX_NULL
#define SYS_SEM_NULL    OS_SEM_NULL
#define SYS_MRTEX_NULL  OS_MUTEX_NULL

typedef os_sem_t        sys_sem_t;
typedef os_mutex_t      sys_mutex_t;
typedef os_mbox_t       sys_mbox_t;
typedef os_thread_t*    sys_thread_t;

static inline u32_t sys_now(void) {
	return (u32_t) os_now();
}

#define sys_jiffies              os_now
#define sys_arch_protect         os_protect
#define sys_arch_unprotect       os_unprotect
#define sys_thread_new           os_thread_new

#define sys_sem_valid            os_sem_valid
#define sys_sem_set_invalid      os_sem_set_invalid

static inline void sys_sem_signal(sys_sem_t *sem) {
	os_sem_signal(sem);
}

static inline void sys_mutex_free(sys_mutex_t *mutex) {
	os_mutex_free(mutex);
}

#define sys_mutex_valid          os_mutex_valid
#define sys_mutex_set_invalid    os_mutex_set_invalid

static inline void sys_mutex_lock(sys_mutex_t *mutex) {
	os_mutex_lock(mutex);
}
static inline void sys_mutex_unlock(sys_mutex_t *mutex) {
	os_mutex_unlock(mutex);
}

#define sys_mbox_free            os_mbox_free
#define sys_mbox_valid           os_mbox_valid
#define sys_mbox_set_invalid     os_mbox_set_invalid

static inline void sys_mbox_post(sys_mbox_t *mbox, void *msg) {
	os_mbox_post(mbox, msg);
}

static inline err_t sys_mbox_trypost(sys_mbox_t *mbox, void *msg) {
	int ecode = sys_mbox_trypost(mbox, msg);
	return ecode ? ERR_MEM : ERR_OK;
}

static inline err_t sys_mbox_trypost_fromisr(sys_mbox_t *mbox, void *msg) {
	int ecode = os_mbox_trypost_fromisr(mbox, msg);
	return ecode ? ERR_MEM : ERR_OK;
}

//miaofng rename to avoid namespace pollution
#define sys_init                 lwip_sys_init

#ifdef  __cplusplus
}
#endif

#endif /* __SYS_ARCH_H__ */

