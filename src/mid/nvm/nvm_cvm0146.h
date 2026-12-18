#ifndef CVM0146_NVM_H
#define CVM0146_NVM_H

#include "nvm.h"

#define CVM_NVM_BLOCK 0x10
#define CVM_NVM_SIZE  16

extern const NvmType cvm_nvm;
void cvm_nvm_init(void);
void cvm_nvm_update(void);

#endif
