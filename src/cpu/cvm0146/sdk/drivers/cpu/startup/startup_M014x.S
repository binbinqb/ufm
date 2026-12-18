; 
;  Copyright (c) 2022, Shenzhen CVA Innovation CO.,LTD
;  All rights reserved.
; 
;  Shenzhen CVA Innovation CO.,LTD (CVA chip) is supplying this file for use
;  exclusively with CVA's microcontroller products. This file can be freely
;  distributed within development tools that are supporting such microcontroller
;  products.
;  
;  THIS SOFTWARE IS PROVIDED "AS IS".  NO WARRANTIES, WHETHER EXPRESS, IMPLIED
;  OR STATUTORY, INCLUDING, BUT NOT LIMITED TO, IMPLIED WARRANTIES OF
;  MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE APPLY TO THIS SOFTWARE.
;  CVA SHALL NOT, IN ANY CIRCUMSTANCES, BE LIABLE FOR SPECIAL, INCIDENTAL,
;  OR CONSEQUENTIAL DAMAGES, FOR ANY REASON WHATSOEVER.


;***************************************************************************
; Version: ARMC Compiler Collection
;***************************************************************************


                PRESERVE8
                THUMB

; Vector Table Mapped to Address 0 at Reset

                AREA    |.text|, CODE, READONLY
                EXPORT  __Vectors
                EXPORT  __RAM_VECTOR_TABLE_SIZE
                EXPORT  __VECTOR_RAM
                EXPORT  __VECTOR_ROM
                EXPORT  __BSS_START
                EXPORT  __BSS_END
                EXPORT  __CODE_ROM
                EXPORT  __CODE_END
                EXPORT  __CODE_RAM
                EXPORT  __DATA_ROM
                EXPORT  __DATA_END
                EXPORT  __DATA_RAM
                EXPORT  __VECTOR_ROM_START
                EXPORT  __VECTOR_ROM_END
                EXPORT  __DATA_RAM_START
                EXPORT  __DATA_RAM_END
                EXPORT  __CUSTOM_SECTION_START
                EXPORT  __CUSTOM_SECTION_END
                EXPORT  __CODE_RAM_START
                EXPORT  __CODE_RAM_END
                EXPORT  __RAM_START
                EXPORT  __RAM_END

                IMPORT  init_data_bss
                IMPORT  __main
                IMPORT  main
                IMPORT  |Image$$VECTOR_ROM$$Base|
                IMPORT  |Image$$VECTOR_ROM$$Limit|
                IMPORT  |Image$$VECTOR_ROM$$Length|
                IMPORT  |Image$$VECTOR_RAM$$Base|
                IMPORT  |Image$$ER_m_text$$Limit|
                IMPORT  |Image$$RW_m_data$$Base|
                IMPORT  |Image$$RW_m_data$$Limit|
                IMPORT  |Image$$RW_m_data$$Length|
                IMPORT  |Image$$RW_m_code$$Base|
                IMPORT  |Image$$RW_m_code$$Limit|
                IMPORT  |Image$$RW_m_code$$Length|
                IMPORT  |Image$$RW_m_custom_section$$Base|
                IMPORT  |Image$$RW_m_custom_section$$Limit|
                IMPORT  |Image$$RW_m_data_2$$ZI$$Base|
                IMPORT  |Image$$RW_m_data_2$$ZI$$Limit|
                IMPORT  |Image$$ARM_LIB_STACK$$ZI$$Limit|

__RAM_VECTOR_TABLE_SIZE DCD  |Image$$VECTOR_ROM$$Length|
__VECTOR_RAM            DCD  |Image$$VECTOR_RAM$$Base|
__VECTOR_ROM            DCD  |Image$$VECTOR_ROM$$Base|
__VECTOR_ROM_START      DCD  |Image$$VECTOR_ROM$$Base|
__VECTOR_ROM_END        DCD  |Image$$VECTOR_ROM$$Limit|
__CODE_RAM              DCD  |Image$$RW_m_code$$Base|
__CODE_RAM_START        DCD  |Image$$RW_m_code$$Base|
__CODE_RAM_END          DCD  |Image$$RW_m_code$$Limit|
__CODE_ROM              DCD  |Image$$RW_m_data$$Length|+|Image$$ER_m_text$$Limit|
__CODE_END              DCD  |Image$$RW_m_data$$Length|+|Image$$ER_m_text$$Limit|+|Image$$RW_m_code$$Length|
__DATA_RAM              DCD  |Image$$RW_m_data$$Base|
__DATA_RAM_START        DCD  |Image$$RW_m_data$$Base|
__DATA_RAM_END          DCD  |Image$$RW_m_data$$Limit|
__DATA_ROM              DCD  |Image$$ER_m_text$$Limit|
__DATA_END              DCD  |Image$$RW_m_data$$Length|+|Image$$ER_m_text$$Limit|
__CUSTOM_SECTION_START  DCD  |Image$$RW_m_custom_section$$Base|
__CUSTOM_SECTION_END    DCD  |Image$$RW_m_custom_section$$Limit|
__BSS_START             DCD  |Image$$RW_m_data_2$$ZI$$Base|
__BSS_END               DCD  |Image$$RW_m_data_2$$ZI$$Limit|
#ifndef __flash_vector_table__
__RAM_START             DCD   |Image$$VECTOR_RAM$$Base|
#else
__RAM_START             DCD   |Image$$RW_m_data$$Base|
#endif
__RAM_END               DCD   |Image$$ARM_LIB_STACK$$ZI$$Limit|

                AREA  RESET, DATA, READONLY
__Vectors       DCD   |Image$$ARM_LIB_STACK$$ZI$$Limit|     ; -16, offset : 000H, Top of Stack
                DCD   Reset_Handler                         ; -15, offset : 004H, Reset Handler
                DCD   NMI_Handler                           ; -14, offset : 008H, NMI Handler
                DCD   HardFault_Handler                     ; -13, offset : 00CH, Hard Fault Handler
                DCD   MemManage_Handler                     ; -12, offset : 010H, MPU Fault Handler
                DCD   BusFault_Handler                      ; -11, offset : 014H, Bus Fault Handler
                DCD   UsageFault_Handler                    ; -10, offset : 018H, Usage Fault Handler
                DCD   Default_Handler                       ; -9, offset : 01CH, Reserved
                DCD   Default_Handler                       ; -8, offset : 020H, Reserved
                DCD   Default_Handler                       ; -7, offset : 024H, Reserved
                DCD   Default_Handler                       ; -6, offset : 028H, Reserved
                DCD   SVC_Handler                           ; -5, offset : 02CH, SVCall Handler
                DCD   DebugMon_Handler                      ; -4, offset : 030H, Debug Monitor Handler
                DCD   Default_Handler                       ; -3, offset : 034H, Reserved
                DCD   PendSV_Handler                        ; -2, offset : 038H, PendSV Handler
                DCD   SysTick_Handler                       ; -1, offset : 03CH, SysTick Handler

                                                            ; External Interrupts
                DCD   DMA0_Handler                          ; 0, offset : 040H, DMA channel 0 transfer complete
                DCD   DMA1_Handler                          ; 1, offset : 044H, DMA channel 1 transfer complete
                DCD   DMA2_Handler                          ; 2, offset : 048H, DMA channel 2 transfer complete
                DCD   DMA3_Handler                          ; 3, offset : 04CH, DMA channel 3 transfer complete
                DCD   DMA4_Handler                          ; 4, offset : 050H, DMA channel 4 transfer complete
                DCD   DMA5_Handler                          ; 5, offset : 054H, DMA channel 5 transfer complete
                DCD   DMA6_Handler                          ; 6, offset : 058H, DMA channel 6 transfer complete
                DCD   DMA7_Handler                          ; 7, offset : 05CH, DMA channel 7 transfer complete
                DCD   DMA8_Handler                          ; 8, offset : 060H, DMA channel 8 transfer complete
                DCD   DMA9_Handler                          ; 9, offset : 064H, DMA channel 9 transfer complete
                DCD   DMA10_Handler                         ; 10, offset : 068H, DMA channel 10 transfer complete
                DCD   DMA11_Handler                         ; 11, offset : 06CH, DMA channel 11 transfer complete
                DCD   DMA12_Handler                         ; 12, offset : 070H, DMA channel 12 transfer complete
                DCD   DMA13_Handler                         ; 13, offset : 074H, DMA channel 13 transfer complete
                DCD   DMA14_Handler                         ; 14, offset : 078H, DMA channel 14 transfer complete
                DCD   DMA15_Handler                         ; 15, offset : 07CH, DMA channel 15 transfer complete
                DCD   DMA_Error_Handler                     ; 16, offset : 080H, DMA error interrupt channels 0-15
                DCD   MCM_Handler                           ; 17, offset : 084H, FPU sources
                DCD   FTFC_Handler                          ; 18, offset : 088H, FTFC Command complete
                DCD   FTFC_ReadCollision_Handler            ; 19, offset : 08CH, FTFC Read collision
                DCD   Default_Handler                       ; 20, offset : 090H, Reserved
                DCD   FTFC_Fault_Handler                    ; 21, offset : 094H, FTFC Double bit fault detect
                DCD   WDOG_Handler                          ; 22, offset : 098H, Single interrupt vector for WDOG
                DCD   EWM_Handler                           ; 23, offset : 09CH, Single interrupt vector for EWM
                DCD   RCM_Handler                           ; 24, offset : 0A0H, RCM Asynchronous Interrupt
                DCD   I2C0_Handler                          ; 25, offset : 0A4H, I2C0 Master Interrupt
                DCD   SPI0_Handler                          ; 26, offset : 0A8H, SPI0 Interrupt
                DCD   SPI1_Handler                          ; 27, offset : 0ACH, SPI1 Interrupt
                DCD   SPI2_Handler                          ; 28, offset : 0B0H, SPI2 Interrupt
                DCD   SPI3_Handler                          ; 29, offset : 0B4H, SPI3 Interrupt
                DCD   Default_Handler                       ; 30, offset : 0B8H, Reserved
                DCD   UART0_RxTx_Handler                    ; 31, offset : 0BCH, UART0 Transmit / Receive Interrupt
                DCD   UART1_RxTx_Handler                    ; 32, offset : 0C0H, UART1 Transmit / Receive Interrupt
                DCD   UART2_RxTx_Handler                    ; 33, offset : 0C4H, UART2 Transmit / Receive Interrupt
                DCD   UART3_RxTx_Handler                    ; 34, offset : 0C8H, UART3 Transmit / Receive Interrupt
                DCD   FCCU_Handler                          ; 35, offset : 0CCH, FCCU Interrupt
                DCD   FCCU_CfgTO_Handler                    ; 36, offset : 0D0H, FCCU Configuration Timeout Interrupt
                DCD   PRNG_Handler                          ; 37, offset : 0D4H, PRNG Interrupt
                DCD   CSE_Handler                           ; 38, offset : 0D8H, CSE Interrupt
                DCD   ADC0_Handler                          ; 39, offset : 0DCH, ADC0 interrupt request
                DCD   ADC1_Handler                          ; 40, offset : 0E0H, ADC1 interrupt request
                DCD   PDB0_Handler                          ; 41, offset : 0E4H, PDB0 interrupt
                DCD   PDB1_Handler                          ; 42, offset : 0E8H, PDB1 interrupt
                DCD   CMP0_Handler                          ; 43, offset : 0ECH, CMP0 interrupt request
                DCD   Default_Handler                       ; 44, offset : 0F0H, Reserved
                DCD   LPTMR0_Handler                        ; 45, offset : 0F4H, LPTIMER interrupt request
                DCD   RTC_Handler                           ; 46, offset : 0F8H, RTC alarm interrupt
                DCD   RTC_Seconds_Handler                   ; 47, offset : 0FCH, RTC seconds interrupt
                DCD   LPIT0_Ch0_Handler                     ; 48, offset : 100H, LPIT0 channel 0 overflow interrupt
                DCD   LPIT0_Ch1_Handler                     ; 49, offset : 104H, LPIT0 channel 1 overflow interrupt
                DCD   LPIT0_Ch2_Handler                     ; 50, offset : 108H, LPIT0 channel 2 overflow interrupt
                DCD   LPIT0_Ch3_Handler                     ; 51, offset : 10CH, LPIT0 channel 3 overflow interrupt
                DCD   Default_Handler                       ; 52, offset : 110H, Reserved
                DCD   PORTA_Handler                         ; 53, offset : 114H, Port A pin detect interrupt
                DCD   PORTB_Handler                         ; 54, offset : 118H, Port B pin detect interrupt
                DCD   PORTC_Handler                         ; 55, offset : 11CH, Port C pin detect interrupt
                DCD   PORTD_Handler                         ; 56, offset : 120H, Port D pin detect interrupt
                DCD   PORTE_Handler                         ; 57, offset : 124H, Port E pin detect interrupt
                DCD   I2S_Slave_Handler                     ; 58, offset : 128H, I2S Slave interrupt
                DCD   I2S_Master_Handler                    ; 59, offset : 12CH, I2S Master interrupt
                DCD   MFT0_Ch0_Ch1_Handler                  ; 60, offset : 130H, MFT0 Channel 0 and 1 interrupt
                DCD   MFT0_Ch2_Ch3_Handler                  ; 61, offset : 134H, MFT0 Channel 2 and 3 interrupt
                DCD   MFT0_Ch4_Ch5_Handler                  ; 62, offset : 138H, MFT0 Channel 4 and 5 interrupt
                DCD   MFT0_Ch6_Ch7_Handler                  ; 63, offset : 13CH, MFT0 Channel 6 and 7 interrupt
                DCD   MFT0_Fault_Handler                    ; 64, offset : 140H, MFT0 Fault interrupt
                DCD   MFT0_Ovf_Reload_Handler               ; 65, offset : 144H, MFT0 Counter overflow and Reload interrupt
                DCD   MFT1_Ch0_Ch1_Handler                  ; 66, offset : 148H, MFT1 Channel 0 and 1 interrupt
                DCD   MFT1_Ch2_Ch3_Handler                  ; 67, offset : 14CH, MFT1 Channel 2 and 3 interrupt
                DCD   MFT1_Ch4_Ch5_Handler                  ; 68, offset : 150H, MFT1 Channel 4 and 5 interrupt
                DCD   MFT1_Ch6_Ch7_Handler                  ; 69, offset : 154H, MFT1 Channel 6 and 7 interrupt
                DCD   MFT1_Fault_Handler                    ; 70, offset : 158H, MFT1 Fault interrupt
                DCD   MFT1_Ovf_Reload_Handler               ; 71, offset : 15CH, MFT1 Counter overflow and Reload interrupt
                DCD   MFT2_Ch0_Ch1_Handler                  ; 72, offset : 160H, MFT2 Channel 0 and 1 interrupt
                DCD   MFT2_Ch2_Ch3_Handler                  ; 73, offset : 164H, MFT2 Channel 2 and 3 interrupt
                DCD   MFT2_Ch4_Ch5_Handler                  ; 74, offset : 168H, MFT2 Channel 4 and 5 interrupt
                DCD   MFT2_Ch6_Ch7_Handler                  ; 75, offset : 16CH, MFT2 Channel 6 and 7 interrupt
                DCD   MFT2_Fault_Handler                    ; 76, offset : 170H, MFT2 Fault interrupt
                DCD   MFT2_Ovf_Reload_Handler               ; 77, offset : 174H, MFT2 Counter overflow and Reload interrupt
                DCD   MFT3_Ch0_Ch1_Handler                  ; 78, offset : 178H, MFT3 Channel 0 and 1 interrupt
                DCD   MFT3_Ch2_Ch3_Handler                  ; 79, offset : 17CH, MFT3 Channel 2 and 3 interrupt
                DCD   MFT3_Ch4_Ch5_Handler                  ; 80, offset : 180H, MFT3 Channel 4 and 5 interrupt
                DCD   MFT3_Ch6_Ch7_Handler                  ; 81, offset : 184H, MFT3 Channel 6 and 7 interrupt
                DCD   MFT3_Fault_Handler                    ; 82, offset : 188H, MFT3 Fault interrupt
                DCD   MFT3_Ovf_Reload_Handler               ; 83, offset : 18CH, MFT3 Counter overflow and Reload interrupt
                DCD   MFT4_Ch0_Ch1_Handler                  ; 84u, offset : 190H, MFT4 Channel 0 and 1 interrupt
                DCD   MFT4_Ch2_Ch3_Handler                  ; 85u, offset : 194H, MFT4 Channel 2 and 3 interrupt
                DCD   MFT4_Ch4_Ch5_Handler                  ; 86u, offset : 198H, MFT4 Channel 4 and 5 interrupt
                DCD   MFT4_Ch6_Ch7_Handler                  ; 87u, offset : 19CH, MFT4 Channel 6 and 7 interrupt
                DCD   MFT4_Fault_Handler                    ; 88u, offset : 1A0H, MFT4 Fault interrupt
                DCD   MFT4_Ovf_Reload_Handler               ; 89u, offset : 1A4H, MFT4 Counter overflow and Reload interrupt
                DCD   MFT5_Ch0_Ch1_Handler                  ; 90u, offset : 1A8H, MFT5 Channel 0 and 1 interrupt
                DCD   MFT5_Ch2_Ch3_Handler                  ; 91u, offset : 1ACH, MFT5 Channel 2 and 3 interrupt
                DCD   MFT5_Ch4_Ch5_Handler                  ; 92u, offset : 1B0H, MFT5 Channel 4 and 5 interrupt
                DCD   MFT5_Ch6_Ch7_Handler                  ; 93u, offset : 1B4H, MFT5 Channel 6 and 7 interrupt
                DCD   MFT5_Fault_Handler                    ; 94u, offset : 1B8H, MFT5 Fault interrupt
                DCD   MFT5_Ovf_Reload_Handler               ; 95u, offset : 1BCH, MFT5 Counter overflow and Reload interrupt
                DCD   CMU_Firc_Handler                      ; 96, offset : 1C0H, CMU FIRC interrupt
                DCD   CMU_Pll_Handler                       ; 97, offset : 1C4H, CMU PLL interrupt
                DCD   CMU_Sosc_Handler                      ; 98, offset : 1C8H, CMU SOSC interrupt
                DCD   Default_Handler                       ; 99, offset : 1CCH, Reserved
                DCD   CAN0_ORed_Handler                     ; 100, offset : 1D0H, CAN0 OR'ed [Bus Off OR Transmit Warning OR Receive Warning]
                DCD   CAN0_Error_Handler                    ; 101, offset : 1D4H, CAN0 Interrupt indicating that errors were detected on the CAN bus
                DCD   CAN0_FrameWakeup_Handler              ; 102, offset : 1D8H, CAN0 Pretended Networking operation is enabled, and a valid message match or timeout during Low Power mode
                DCD   CAN0_ORed_0_15_MB_Handler             ; 103, offset : 1DCH, CAN0 OR'ed Message buffer (0-15)
                DCD   CAN0_ORed_16_31_MB_Handler            ; 104, offset : 1E0H, CAN0 OR'ed Message buffer (16-31)
                DCD   CAN0_ORed_32_47_MB_Handler            ; 105, offset : 1E4H, CAN0 OR'ed Message buffer (32-47)
                DCD   CAN0_ORed_48_63_MB_Handler            ; 106, offset : 1E8H, CAN0 OR'ed Message buffer (48-63)
                DCD   CAN0_ORed_64_79_MB_Handler            ; 107, offset : 1ECH, CAN0 OR'ed Message buffer (64-79)
                DCD   CAN0_ORed_80_95_MB_Handler            ; 108, offset : 1F0H, CAN0 OR'ed Message buffer (80-95)
                DCD   CAN0_EdgeWakeup_Handler               ; 109, offset : 1F4H, CAN0 self wakeup by edge
                DCD   CAN0_EccErr_Handler                   ; 110, offset : 1F8H, CAN0 ECC error
                DCD   CAN0_ERxFIFO_Handler                  ; 111, offset : 1FCH, CAN0 Enhanced Rx FIFO related interrupts
                DCD   CAN1_ORed_Handler                     ; 112, offset : 200H, CAN1 OR'ed [Bus Off OR Transmit Warning OR Receive Warning]
                DCD   CAN1_Error_Handler                    ; 113, offset : 204H, CAN1 Interrupt indicating that errors were detected on the CAN bus
                DCD   CAN1_EccErr_Handler                   ; 114, offset : 208H, CAN1 ECC error
                DCD   CAN1_ORed_0_15_MB_Handler             ; 115, offset : 20CH, CAN1 OR'ed Message buffer (0-15)
                DCD   CAN1_ORed_16_31_MB_Handler            ; 116, offset : 210H, CAN1 OR'ed Message buffer (16-31)
                DCD   CAN1_ORed_32_47_MB_Handler            ; 117, offset : 214H, CAN1 OR'ed Message buffer (32-47)
                DCD   CAN1_ORed_48_63_MB_Handler            ; 118, offset : 218H, CAN1 OR'ed Message buffer (48-63)
                DCD   CAN1_EdgeWakeup_Handler               ; 119, offset : 21CH, CAN1 self wakeup by edge
                DCD   CAN2_ORed_Handler                     ; 120, offset : 220H, CAN2 OR'ed [Bus Off OR Transmit Warning OR Receive Warning]
                DCD   CAN2_Error_Handler                    ; 121, offset : 224H, CAN2 Interrupt indicating that errors were detected on the CAN bus
                DCD   CAN2_EccErr_Handler                   ; 122, offset : 228H, CAN2 ECC error
                DCD   CAN2_ORed_0_15_MB_Handler             ; 123, offset : 22CH, CAN2 OR'ed Message buffer (0-15)
                DCD   CAN2_ORed_16_31_MB_Handler            ; 124, offset : 230H, CAN2 OR'ed Message buffer (16-32)
                DCD   Default_Handler                       ; 125, offset : 234H, Reserved
                DCD   Default_Handler                       ; 126, offset : 238H, Reserved
                DCD   CAN2_EdgeWakeup_Handler               ; 127, offset : 23CH, CAN2 self wakeup by edge
                DCD   CAN3_ORed_Handler                     ; 128, offset : 240H, CAN3 OR'ed [Bus Off OR Transmit Warning OR Receive Warning]
                DCD   CAN3_Error_Handler                    ; 129, offset : 244H, CAN3 Interrupt indicating that errors were detected on the CAN bus
                DCD   CAN3_EccErr_Handler                   ; 130, offset : 248H, CAN3 ECC error
                DCD   CAN3_ORed_0_15_MB_Handler             ; 131, offset : 24CH, CAN3 OR'ed Message buffer (0-15)
                DCD   CAN3_ORed_16_31_MB_Handler            ; 132, offset : 250H, CAN3 OR'ed Message buffer (16-31)
                DCD   Default_Handler                       ; 133, offset : 254H, Reserved
                DCD   Default_Handler                       ; 134, offset : 258H, Reserved
                DCD   CAN3_EdgeWakeup_Handler               ; 135, offset : 25CH, CAN3 self wakeup by edge
                DCD   Default_Handler                       ; 136
                DCD   Default_Handler                       ; 137
                DCD   Default_Handler                       ; 138
                DCD   Default_Handler                       ; 139
                DCD   Default_Handler                       ; 140
                DCD   Default_Handler                       ; 141
                DCD   Default_Handler                       ; 142
                DCD   Default_Handler                       ; 143
                DCD   Default_Handler                       ; 144
                DCD   Default_Handler                       ; 145
                DCD   Default_Handler                       ; 146
                DCD   Default_Handler                       ; 147
                DCD   Default_Handler                       ; 148
                DCD   Default_Handler                       ; 149
                DCD   Default_Handler                       ; 150
                DCD   Default_Handler                       ; 151
                DCD   Default_Handler                       ; 152
                DCD   Default_Handler                       ; 153
                DCD   Default_Handler                       ; 154
                DCD   Default_Handler                       ; 155
                DCD   Default_Handler                       ; 156
                DCD   Default_Handler                       ; 157
                DCD   Default_Handler                       ; 158
                DCD   Default_Handler                       ; 159
                DCD   Default_Handler                       ; 160
                DCD   Default_Handler                       ; 161
                DCD   Default_Handler                       ; 162
                DCD   Default_Handler                       ; 163
                DCD   Default_Handler                       ; 164
                DCD   Default_Handler                       ; 165
                DCD   Default_Handler                       ; 166
                DCD   Default_Handler                       ; 167
                DCD   Default_Handler                       ; 168
                DCD   Default_Handler                       ; 169
                DCD   Default_Handler                       ; 170
                DCD   Default_Handler                       ; 171
                DCD   Default_Handler                       ; 172
                DCD   Default_Handler                       ; 173
                DCD   Default_Handler                       ; 174
                DCD   Default_Handler                       ; 175
                DCD   Default_Handler                       ; 176
                DCD   Default_Handler                       ; 177
                DCD   Default_Handler                       ; 178
                DCD   Default_Handler                       ; 179
                DCD   Default_Handler                       ; 180
                DCD   Default_Handler                       ; 181
                DCD   Default_Handler                       ; 182
                DCD   Default_Handler                       ; 183
                DCD   Default_Handler                       ; 184
                DCD   Default_Handler                       ; 185
                DCD   Default_Handler                       ; 186
                DCD   Default_Handler                       ; 187
                DCD   Default_Handler                       ; 188
                DCD   Default_Handler                       ; 189
                DCD   Default_Handler                       ; 190
                DCD   Default_Handler                       ; 191
                DCD   Default_Handler                       ; 192
                DCD   Default_Handler                       ; 193
                DCD   Default_Handler                       ; 194
                DCD   Default_Handler                       ; 195
                DCD   Default_Handler                       ; 196
                DCD   Default_Handler                       ; 197
                DCD   Default_Handler                       ; 198
                DCD   Default_Handler                       ; 199
                DCD   Default_Handler                       ; 200
                DCD   Default_Handler                       ; 201
                DCD   Default_Handler                       ; 202
                DCD   Default_Handler                       ; 203
                DCD   Default_Handler                       ; 204
                DCD   Default_Handler                       ; 205
                DCD   Default_Handler                       ; 206
                DCD   Default_Handler                       ; 207
                DCD   Default_Handler                       ; 208
                DCD   Default_Handler                       ; 209
                DCD   Default_Handler                       ; 210
                DCD   Default_Handler                       ; 211
                DCD   Default_Handler                       ; 212
                DCD   Default_Handler                       ; 213
                DCD   Default_Handler                       ; 214
                DCD   Default_Handler                       ; 215
                DCD   Default_Handler                       ; 216
                DCD   Default_Handler                       ; 217
                DCD   Default_Handler                       ; 218
                DCD   Default_Handler                       ; 219
                DCD   Default_Handler                       ; 220
                DCD   Default_Handler                       ; 221
                DCD   Default_Handler                       ; 222
                DCD   Default_Handler                       ; 223
                DCD   Default_Handler                       ; 224
                DCD   Default_Handler                       ; 225
                DCD   Default_Handler                       ; 226
                DCD   Default_Handler                       ; 227
                DCD   Default_Handler                       ; 228
                DCD   Default_Handler                       ; 229
                DCD   Default_Handler                       ; 230
                DCD   Default_Handler                       ; 231
                DCD   Default_Handler                       ; 232
                DCD   Default_Handler                       ; 233
                DCD   Default_Handler                       ; 234
                DCD   Default_Handler                       ; 235
                DCD   Default_Handler                       ; 236
                DCD   Default_Handler                       ; 237
                DCD   Default_Handler                       ; 238
                DCD   Default_Handler                       ; 239
__Vectors_End
__Vectors_Size  EQU     __Vectors_End - __Vectors

                AREA    |.text|, CODE, READONLY

Reset_Handler   PROC
                ALIGN   4
                EXPORT  Reset_Handler                      [WEAK]
                IMPORT  SystemInit

                CPSID   I               ; Mask interrupts

#ifdef START_FROM_FLASH
                ; Init ECC RAM
                LDR     R1, =__RAM_START
                LDR     R1, [R1]
                LDR     R2, =__RAM_END
                LDR     R2, [R2]
                SUBS    R2, R1
                SUBS    R2, #1
                BLE LC5

                MOVS    R0, #0
                MOVS    R3, #4
LC4
                STR     R0, [R1]
                ADD     R1, R1, R3
                SUBS    R2, #4
                BGE LC4
LC5
                NOP
#endif

                LDR     R0, =0xE000ED08
                LDR     R1, =__Vectors
                STR     R1, [R0]
                LDR     R2, [R1]
                MSR     MSP, R2
#ifndef __NO_SYSTEM_INIT
                LDR     R0, =SystemInit
                BLX     R0
#endif
                LDR     R0, =init_data_bss
                BLX     R0
                CPSIE   i               ; Unmask interrupts
                LDR     R0, =__main
                BLX     R0
                ENDP

; Dummy Exception Handlers (infinite loops which can be modified)
NMI_Handler\
                PROC
                EXPORT  NMI_Handler                        [WEAK]
                B       .
                ENDP
HardFault_Handler\
                PROC
                EXPORT  HardFault_Handler                  [WEAK]
                B       .
                ENDP
MemManage_Handler\
                PROC
                EXPORT  MemManage_Handler                  [WEAK]
                B       .
                ENDP
BusFault_Handler\
                PROC
                EXPORT  BusFault_Handler                   [WEAK]
                B       .
                ENDP
UsageFault_Handler\
                PROC
                EXPORT  UsageFault_Handler                 [WEAK]
                B       .
                ENDP
SVC_Handler\
                PROC
                EXPORT  SVC_Handler                        [WEAK]
                B       .
                ENDP
DebugMon_Handler\
                PROC
                EXPORT  DebugMon_Handler                   [WEAK]
                B       .
                ENDP
PendSV_Handler\
                PROC
                EXPORT  PendSV_Handler                     [WEAK]
                B       .
                ENDP
SysTick_Handler\
                PROC
                EXPORT  SysTick_Handler                    [WEAK]
                B       .
                ENDP

; Macro to define default exception/interrupt handlers.
; Default handler are weak symbols with an endless loop.
; They can be overwritten by real handlers.
                MACRO
                Set_Default_Handler  $Handler_Name
$Handler_Name   PROC
                EXPORT  $Handler_Name                      [WEAK]
                B        .
                ENDP
                MEND

; Exception Handlers

                Set_Default_Handler     Default_Handler
                Set_Default_Handler     DMA0_Handler
                Set_Default_Handler     DMA1_Handler
                Set_Default_Handler     DMA2_Handler
                Set_Default_Handler     DMA3_Handler
                Set_Default_Handler     DMA4_Handler
                Set_Default_Handler     DMA5_Handler
                Set_Default_Handler     DMA6_Handler
                Set_Default_Handler     DMA7_Handler
                Set_Default_Handler     DMA8_Handler
                Set_Default_Handler     DMA9_Handler
                Set_Default_Handler     DMA10_Handler
                Set_Default_Handler     DMA11_Handler
                Set_Default_Handler     DMA12_Handler
                Set_Default_Handler     DMA13_Handler
                Set_Default_Handler     DMA14_Handler
                Set_Default_Handler     DMA15_Handler
                Set_Default_Handler     DMA_Error_Handler
                Set_Default_Handler     MCM_Handler
                Set_Default_Handler     FTFC_Handler
                Set_Default_Handler     FTFC_ReadCollision_Handler
                Set_Default_Handler     FTFC_Fault_Handler
                Set_Default_Handler     WDOG_Handler
                Set_Default_Handler     EWM_Handler
                Set_Default_Handler     RCM_Handler
                Set_Default_Handler     I2C0_Handler
                Set_Default_Handler     SPI0_Handler
                Set_Default_Handler     SPI1_Handler
                Set_Default_Handler     SPI2_Handler
                Set_Default_Handler     SPI3_Handler
                Set_Default_Handler     UART0_RxTx_Handler
                Set_Default_Handler     UART1_RxTx_Handler
                Set_Default_Handler     UART2_RxTx_Handler
                Set_Default_Handler     UART3_RxTx_Handler
                Set_Default_Handler     FCCU_Handler
                Set_Default_Handler     FCCU_CfgTO_Handler
                Set_Default_Handler     PRNG_Handler
                Set_Default_Handler     CSE_Handler
                Set_Default_Handler     ADC0_Handler
                Set_Default_Handler     ADC1_Handler
                Set_Default_Handler     PDB0_Handler
                Set_Default_Handler     PDB1_Handler
                Set_Default_Handler     CMP0_Handler
                Set_Default_Handler     LPTMR0_Handler
                Set_Default_Handler     RTC_Handler
                Set_Default_Handler     RTC_Seconds_Handler
                Set_Default_Handler     LPIT0_Ch0_Handler
                Set_Default_Handler     LPIT0_Ch1_Handler
                Set_Default_Handler     LPIT0_Ch2_Handler
                Set_Default_Handler     LPIT0_Ch3_Handler
                Set_Default_Handler     PORTA_Handler
                Set_Default_Handler     PORTB_Handler
                Set_Default_Handler     PORTC_Handler
                Set_Default_Handler     PORTD_Handler
                Set_Default_Handler     PORTE_Handler
                Set_Default_Handler     I2S_Slave_Handler
                Set_Default_Handler     I2S_Master_Handler
                Set_Default_Handler     MFT0_Ch0_Ch1_Handler
                Set_Default_Handler     MFT0_Ch2_Ch3_Handler
                Set_Default_Handler     MFT0_Ch4_Ch5_Handler
                Set_Default_Handler     MFT0_Ch6_Ch7_Handler
                Set_Default_Handler     MFT0_Fault_Handler
                Set_Default_Handler     MFT0_Ovf_Reload_Handler
                Set_Default_Handler     MFT1_Ch0_Ch1_Handler
                Set_Default_Handler     MFT1_Ch2_Ch3_Handler
                Set_Default_Handler     MFT1_Ch4_Ch5_Handler
                Set_Default_Handler     MFT1_Ch6_Ch7_Handler
                Set_Default_Handler     MFT1_Fault_Handler
                Set_Default_Handler     MFT1_Ovf_Reload_Handler
                Set_Default_Handler     MFT2_Ch0_Ch1_Handler
                Set_Default_Handler     MFT2_Ch2_Ch3_Handler
                Set_Default_Handler     MFT2_Ch4_Ch5_Handler
                Set_Default_Handler     MFT2_Ch6_Ch7_Handler
                Set_Default_Handler     MFT2_Fault_Handler
                Set_Default_Handler     MFT2_Ovf_Reload_Handler
                Set_Default_Handler     MFT3_Ch0_Ch1_Handler
                Set_Default_Handler     MFT3_Ch2_Ch3_Handler
                Set_Default_Handler     MFT3_Ch4_Ch5_Handler
                Set_Default_Handler     MFT3_Ch6_Ch7_Handler
                Set_Default_Handler     MFT3_Fault_Handler
                Set_Default_Handler     MFT3_Ovf_Reload_Handler
                Set_Default_Handler     MFT4_Ch0_Ch1_Handler
                Set_Default_Handler     MFT4_Ch2_Ch3_Handler
                Set_Default_Handler     MFT4_Ch4_Ch5_Handler
                Set_Default_Handler     MFT4_Ch6_Ch7_Handler
                Set_Default_Handler     MFT4_Fault_Handler
                Set_Default_Handler     MFT4_Ovf_Reload_Handler
                Set_Default_Handler     MFT5_Ch0_Ch1_Handler
                Set_Default_Handler     MFT5_Ch2_Ch3_Handler
                Set_Default_Handler     MFT5_Ch4_Ch5_Handler
                Set_Default_Handler     MFT5_Ch6_Ch7_Handler
                Set_Default_Handler     MFT5_Fault_Handler
                Set_Default_Handler     MFT5_Ovf_Reload_Handler
                Set_Default_Handler     CMU_Firc_Handler
                Set_Default_Handler     CMU_Pll_Handler
                Set_Default_Handler     CMU_Sosc_Handler
                Set_Default_Handler     CAN0_ORed_Handler
                Set_Default_Handler     CAN0_Error_Handler
                Set_Default_Handler     CAN0_FrameWakeup_Handler
                Set_Default_Handler     CAN0_ORed_0_15_MB_Handler
                Set_Default_Handler     CAN0_ORed_16_31_MB_Handler
                Set_Default_Handler     CAN0_ORed_32_47_MB_Handler
                Set_Default_Handler     CAN0_ORed_48_63_MB_Handler
                Set_Default_Handler     CAN0_ORed_64_79_MB_Handler
                Set_Default_Handler     CAN0_ORed_80_95_MB_Handler
                Set_Default_Handler     CAN0_EdgeWakeup_Handler
                Set_Default_Handler     CAN0_EccErr_Handler
                Set_Default_Handler     CAN0_ERxFIFO_Handler
                Set_Default_Handler     CAN1_ORed_Handler
                Set_Default_Handler     CAN1_Error_Handler
                Set_Default_Handler     CAN1_EccErr_Handler
                Set_Default_Handler     CAN1_ORed_0_15_MB_Handler
                Set_Default_Handler     CAN1_ORed_16_31_MB_Handler
                Set_Default_Handler     CAN1_ORed_32_47_MB_Handler
                Set_Default_Handler     CAN1_ORed_48_63_MB_Handler
                Set_Default_Handler     CAN1_EdgeWakeup_Handler
                Set_Default_Handler     CAN2_ORed_Handler
                Set_Default_Handler     CAN2_Error_Handler
                Set_Default_Handler     CAN2_EccErr_Handler
                Set_Default_Handler     CAN2_ORed_0_15_MB_Handler
                Set_Default_Handler     CAN2_ORed_16_31_MB_Handler
                Set_Default_Handler     CAN2_EdgeWakeup_Handler
                Set_Default_Handler     CAN3_ORed_Handler
                Set_Default_Handler     CAN3_Error_Handler
                Set_Default_Handler     CAN3_EccErr_Handler
                Set_Default_Handler     CAN3_ORed_0_15_MB_Handler
                Set_Default_Handler     CAN3_ORed_16_31_MB_Handler
                Set_Default_Handler     CAN3_EdgeWakeup_Handler

                ALIGN
                END
