/**
 * @file boot_handoff.h
 * @author binbina <qingbinjia@qq.com>
 * @brief EVB 启动交接。单次请求只能选择启动路径，不承担产品鉴权。
 */
#ifndef UFM_BOOT_HANDOFF_H
#define UFM_BOOT_HANDOFF_H
#include <stdbool.h>
#include <stdint.h>

/* 两个目标共用 scatter 保留区，位于启动代码清零的 VECTOR_RAM 之前。 */
#define BOOT_HANDOFF_AVAILABLE UINT32_C(0x55464D41)
#define BOOT_HANDOFF_REQUEST   UINT32_C(0x55464D52)

typedef struct {
    uint32_t tag;
    uint32_t inverse;
} boot_handoff_t;

extern volatile boot_handoff_t boot_mailbox __asm("Image$$BOOT_HANDOFF$$Base");

/** @brief 复位前最后写入标志，拒绝只写了一半的请求。 */
static inline void boot_handoff_store(uint32_t tag)
{
    boot_mailbox.tag = 0U;
    boot_mailbox.inverse = ~tag;
    boot_mailbox.tag = tag;
}

/** @brief 仅在已初始化的交接区检查一对互补字。 */
static inline bool boot_handoff_matches(uint32_t tag)
{
    return boot_mailbox.tag == tag && boot_mailbox.inverse == ~tag;
}
#endif
