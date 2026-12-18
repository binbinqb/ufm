#include "ulp/sys.h"
#include "os_arch.h"

os_prot_t os_protect(void)
{
	TOS_CPU_CPSR_ALLOC();
	TOS_CPU_INT_DISABLE();
	return cpu_cpsr;
}

void os_unprotect(os_prot_t cpu_cpsr)
{
	TOS_CPU_INT_ENABLE();
}

#if TOS_CFG_OBJECT_VERIFY_EN > 0u
int os_sem_valid(os_sem_t *sem)
{
	return sem->knl_obj.type == KNL_OBJ_TYPE_SEMAPHORE;
}

void os_sem_set_invalid(os_sem_t *sem)
{
	sem->knl_obj.type = KNL_OBJ_TYPE_NONE;
}
#else
	#error  "need TOS_CFG_OBJECT_VERIFY_EN > 0u"
#endif

/*return -1 in case timeout, else ms elapsed*/
int os_sem_wait(os_sem_t *sem, int ms)
{
	k_tick_t wait_tick = TOS_TIME_FOREVER; //block forever
	k_tick_t start_tick = os_now();

	if (sem == OS_SEM_NULL)
		return -1;

	if(ms) {
		wait_tick = tos_millisec2tick(ms);
		wait_tick = wait_tick == 0 ? 1 : wait_tick;
	}

	if (tos_sem_pend(sem, wait_tick) == K_ERR_NONE) {
		int ms_elapsed = tos_tick2millisec(os_now() - start_tick);
		return ms_elapsed;
	}

	return -1;
}

#if TOS_CFG_OBJECT_VERIFY_EN > 0u
int os_mutex_valid(os_mutex_t *mutex)
{
	return mutex->knl_obj.type == KNL_OBJ_TYPE_MUTEX;
}

void os_mutex_set_invalid(os_mutex_t *mutex)
{
	mutex->knl_obj.type = KNL_OBJ_TYPE_NONE;
}
#else
	#error  "need TOS_CFG_OBJECT_VERIFY_EN > 0u"
#endif

os_thread_t* os_thread_new(
	const char *name,
	os_thread_entry_t entry,
	void *arg,
	int stacksize,
	int prio
)
{
	int ecode = -1;
	k_task_t *task = NULL;
	k_stack_t *task_stack= NULL;
	k_err_t rc;

	task = tos_mmheap_calloc(1, sizeof(k_task_t));
	sys_verify(task != NULL);

	task_stack = tos_mmheap_alloc(stacksize);
	sys_verify(task_stack != NULL);

	rc = tos_task_create(
		task,
		(char*)name,
		entry,
		arg,
		prio,
		task_stack,
		stacksize,
		20
	);

	sys_verify(rc == K_ERR_NONE);
	ecode = 0;

error:
	if(ecode) {
		if(task_stack) {
			tos_mmheap_free(task_stack);
			task_stack = NULL;
		}
		if(task) {
			tos_mmheap_free(task);
			task = NULL;
		}
	}
	return task;
}

int os_mbox_new(os_mbox_t *mbox, int size)
{
	int ecode = -1;
	void *pool = tos_mmheap_alloc(sizeof(void *) * size);
	if(pool) {
		k_err_t err = tos_msg_q_create(mbox, pool, size);
		ecode = err ? -1 : 0;
	}
	return ecode;
}

void os_mbox_free(os_mbox_t *mbox)
{
	tos_mmheap_free(mbox->ring_q.pool);
	tos_msg_q_destroy(mbox);
}

#if TOS_CFG_OBJECT_VERIFY_EN > 0u
int os_mbox_valid(os_mbox_t *mbox)
{
	return mbox->knl_obj.type == KNL_OBJ_TYPE_MESSAGE_QUEUE;
}

void os_mbox_set_invalid(os_mbox_t *mbox)
{
	mbox->knl_obj.type = KNL_OBJ_TYPE_NONE;
}
#else
	#error  "need TOS_CFG_OBJECT_VERIFY_EN > 0u"
#endif

int os_mbox_fetch(os_mbox_t *q, void **msg, int ms)
{
	k_tick_t wait_tick = TOS_TIME_FOREVER;
	k_tick_t start_tick = os_now();
	void *dummyptr;

	msg = msg ? msg : &dummyptr;
	start_tick = os_now();

	if(ms) {
		wait_tick = tos_millisec2tick(ms);
		wait_tick = wait_tick == 0 ? 1 : wait_tick;
	}

	if(tos_msg_q_pend(q, &(*msg), wait_tick) == K_ERR_NONE) {
		int ms_elapsed = tos_tick2millisec(os_now() - start_tick);
		return ms_elapsed;
	}

	*msg = NULL;
	return -1;
}

int os_mbox_tryfetch(os_mbox_t *q, void **msg)
{

	void *dummyptr;
	msg = msg ? msg : &dummyptr;
	k_err_t err = tos_msg_q_pend(q, &(*msg), 0);
	return (err == K_ERR_NONE) ? 0 : -1;
}
