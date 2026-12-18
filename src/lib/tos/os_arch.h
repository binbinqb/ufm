#ifndef __RTOS_ARCH_H__
#define __RTOS_ARCH_H__

#include <tos_k.h>

#ifdef  __cplusplus
extern "C" {
#endif

#define OS_MBOX_NULL  (k_msg_q_t*)K_NULL
#define OS_SEM_NULL   (k_sem_t*)K_NULL
#define OS_MUTEX_NULL (k_mutex_t*)K_NULL

typedef k_sem_t os_sem_t;
typedef k_mutex_t os_mutex_t;
typedef k_msg_q_t os_mbox_t;
typedef k_task_t os_thread_t;

typedef int os_prot_t;
typedef k_task_entry_t os_thread_entry_t;

#define os_now tos_systick_get
os_prot_t os_protect(void);
void os_unprotect(os_prot_t cpu_cpsr);

os_thread_t* os_thread_new(
	const char *name,
	os_thread_entry_t entry,
	void *arg,
	int stacksize,
	int prio
);

#define os_sem_new tos_sem_create
#define os_sem_free tos_sem_destroy
int os_sem_valid(os_sem_t *sem);
void os_sem_set_invalid(os_sem_t *sem);
int os_sem_wait(os_sem_t *sem, int ms);
#define os_sem_signal tos_sem_post

#define os_mutex_new tos_mutex_create
#define os_mutex_free tos_mutex_destroy
int os_mutex_valid(os_mutex_t *mutex);
void os_mutex_set_invalid(os_mutex_t *mutex);
#define os_mutex_lock tos_mutex_pend
#define os_mutex_unlock tos_mutex_post

int os_mbox_new(os_mbox_t *mbox, int size);
void os_mbox_free(os_mbox_t *mbox);
int os_mbox_valid(os_mbox_t *mbox);
void os_mbox_set_invalid(os_mbox_t *mbox);
#define os_mbox_post tos_msg_q_post
#define os_mbox_trypost os_mbox_post
#define os_mbox_trypost_fromisr os_mbox_post
int os_mbox_fetch(os_mbox_t *q, void **msg, int ms);
int os_mbox_tryfetch(os_mbox_t *q, void **msg);

#ifdef  __cplusplus
}
#endif

#endif /* __RTOS_ARCH_H__ */

