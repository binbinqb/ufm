#ifndef WDG_CVM0146_H
#define WDG_CVM0146_H

void cvm_wdg_init(void);

/* Optional board overrides for EWM or an external supervisor.
 * Service runs once per completed main loop. The board owns the timing
 * window and must not block while waiting for the next feed. */
void cvm_external_wdg_init(void);
void cvm_external_wdg_service(void);

#endif
