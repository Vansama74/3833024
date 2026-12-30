/**
 * @file        pl_crc.c
 * @brief       CRC 硬件抽象（hw_pl_initcall 优先级 3）
 *
 * 封装 STM32F4 硬件 CRC32 单元（多项式 0x4C11DB7）。
 */

#include "pl_crc.h"
#include "crc.h"
#include "initcall.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

void pl_crc_init(void)
{
    MX_CRC_Init();
}
hw_pl_initcall(pl_crc_init);

pl_crc_handle_t pl_crc_get_handle(void)
{
    return (pl_crc_handle_t)&hcrc;
}

static uint32_t crc_words(const uint8_t *data, size_t len)
{
    if (((uintptr_t)data & 3U) == 0U && (len & 3U) == 0U)
        return HAL_CRC_Calculate(&hcrc, (uint32_t *)data, len / 4U);

    /* 分块边界保持整字，仅末字不足 4 字节时补零。 */
    uint32_t buf[8];
    uint32_t crc;
    __HAL_CRC_DR_RESET(&hcrc);
    do {
        const size_t n = len < sizeof(buf) ? len : sizeof(buf);
        if (n & 3U)
            buf[n / 4U] = 0U;
        memcpy(buf, data, n);
        crc = HAL_CRC_Accumulate(&hcrc, buf, (n + 3U) / 4U);
        data += n;
        len -= n;
    } while (len);
    return crc;
}

uint32_t pl_crc32_calc(pl_crc_handle_t h, const uint8_t *data, size_t len)
{
    (void)h;

    /* 从复位到取回结果独占 CRC，保留启动期和外层已挂起的调度状态。 */
    const bool running = xTaskGetSchedulerState() == taskSCHEDULER_RUNNING;
    if (running)
        vTaskSuspendAll();
    const uint32_t crc = crc_words(data, len);
    if (running)
        (void)xTaskResumeAll();
    return crc;
}
