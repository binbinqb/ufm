/**
 *  \file hp433.h
 *  \brief
 *  miaofng@2019/05/09 init version
 *
 */

#ifndef __HP433_H__
#define __HP433_H__

int hp433_report(hpbase_card_t *card);
void hp433_on_halt_enter(void);
void hp433_on_halt_exit(void);

int hp433_init(void);
#endif
