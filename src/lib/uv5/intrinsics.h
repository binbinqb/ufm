#ifndef __INTRINSICS_H__
#define __INTRINSICS_H__

#ifdef __ICCARM__
  #error "File intrinsics.h can only be used without iccarm."
#endif

#include "ulp/sys.h"

#define __disable_interrupt __disable_irq
#define __enable_interrupt __enable_irq

#endif
