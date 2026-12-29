/**
 * @file    app_ldi_int_cfg.c
 * @brief   LDI 配置与云南信息提示屏字号持久化：内部 Sector 11 单库槽式追加日志
 *
 * 本文件实现契约 ①②③④（见 app_ldi_int_cfg.h 文件头）。
 * 详见 doc/07_LDI与IAP配置解耦/02_decoupling_solutions.md §18
 */

#include "app_ldi_int_cfg.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "app_board_net_cfg.h"
#include "dev_flash_int.h"
#include "dev_storage.h"
#include "initcall.h"
#include "pl_crc.h"

/* 布局不变量（改前须复算，越限后果与判据见 doc/07 02 §18.1；业务代码不写断言，
 * doc/18_注释规范.md §2 第 10 条）：v2 记录 ≤ 256B 槽宽且 crc32 偏移 4 对齐（现 196B/192）；
 * v1 记录同（现 192B/188）。 */

/* ---- 内部 Sector 11 存储实例（两类记录共用空槽和轮转逻辑） ---- */
static dev_flash_int_t g_ldi_int_cfg_flash = {
    .me        = {.capacity = APP_LDI_INT_CFG_SIZE},
    .base_addr = APP_LDI_INT_CFG_ADDR,
    .sector    = PL_FLASH_SECTOR_11,
};

/* ---- ops 绑定（hw_dev_initcall，与 app_board_net_cfg 同款） ---- */
static void _app_ldi_int_cfg_storage_init(void)
{
    g_ldi_int_cfg_flash.me.ops = &flash_int_ops;
}
hw_dev_initcall(_app_ldi_int_cfg_storage_init);

/* 保存重入保护：0AH/0BH（ldi_handle_task）与上电自愈（init_task）可能分属不同任务，
 * 而 Flash 解锁→编程→上锁区间不可交叉，否则擦写序列互相打断。 */
static volatile uint8_t s_saving;

static bool _save_enter(void)
{
    bool ok = false;
    taskENTER_CRITICAL();
    if (s_saving == 0U) {
        s_saving = 1U;
        ok       = true;
    }
    taskEXIT_CRITICAL();
    return ok;
}

static void _save_leave(void)
{
    taskENTER_CRITICAL();
    s_saving = 0U;
    taskEXIT_CRITICAL();
}

/* ================================================================
 *  内部辅助（纯内存映射读，不经 dev_storage 虚表）
 * ================================================================ */

/** @brief 内部库槽号 → 记录指针（基址与槽长均 4 字节对齐；内部 Flash 可直接读） */
static const app_ldi_int_cfg_record_t *_slot(uint32_t idx)
{
    return (const app_ldi_int_cfg_record_t *)(uintptr_t)(APP_LDI_INT_CFG_ADDR +
                                                        idx * APP_LDI_INT_CFG_SLOT_SIZE);
}

/** @brief 空槽判定：整槽 256B 全 0xFF（擦除态） */
/* 必须整槽判空：只查 magic 会把「magic 未写成但槽内已有残留」的半写槽误判为空槽，
 * 再次编程即叠加写坏，破坏「掉电只毁正在写的那个槽」的追加语义。 */
static bool _slot_blank(uint32_t idx)
{
    const volatile uint8_t *p =
        (const volatile uint8_t *)(uintptr_t)(APP_LDI_INT_CFG_ADDR + idx * APP_LDI_INT_CFG_SLOT_SIZE);

    for (uint32_t i = 0; i < APP_LDI_INT_CFG_SLOT_SIZE; i++) {
        if (p[i] != 0xFFU)
            return false;
    }
    return true;
}

/** @brief v2 记录校验：magic + version + CRC32（覆盖 [0, offsetof(crc32))） */
static bool _rec_valid_v2(const app_ldi_int_cfg_record_t *rec)
{
    if (rec->magic != APP_LDI_INT_CFG_MAGIC)
        return false;
    if (rec->version != APP_LDI_INT_CFG_VERSION)
        return false;

    uint32_t crc = pl_crc32_calc(pl_crc_get_handle(), (const uint8_t *)rec,
                                 (uint32_t)offsetof(app_ldi_int_cfg_record_t, crc32));
    return rec->crc32 == crc;
}

/** @brief v1 记录校验（无 seq 字段，仅装载识别，视为 seq=0） */
static bool _rec_valid_v1(const app_ldi_int_cfg_record_v1_t *rec)
{
    if (rec->magic != APP_LDI_INT_CFG_MAGIC)
        return false;
    if (rec->version != 1U)
        return false;

    uint32_t crc = pl_crc32_calc(pl_crc_get_handle(), (const uint8_t *)rec,
                                 (uint32_t)offsetof(app_ldi_int_cfg_record_v1_t, crc32));
    return rec->crc32 == crc;
}

/**
 * @brief 单槽校验（版本字段分流）：v2 → seq 取自记录；v1 → seq=0；其余/损坏 → 无效
 *
 * @return true 且 *seq 有效；false 记录不可用（*seq 未定义）
 */
static bool _rec_check(const app_ldi_int_cfg_record_t *rec, uint32_t *seq)
{
    if (_rec_valid_v2(rec)) {
        *seq = rec->seq;
        return true;
    }
    /* v1 记录与 v2 共用槽宽/魔数，仅缺 seq 字段，按 seq=0 参与排序 */
    if (_rec_valid_v1((const app_ldi_int_cfg_record_v1_t *)rec)) {
        *seq = 0U;
        return true;
    }
    return false;
}

/* 与 LDI v1/v2 分开识别。槽尾仍为空白，半写记录不参与选取。 */
#define YN_FONT_MAGIC (0x594E4946U)
typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;
    uint32_t index;
    uint32_t crc32;
} font_record_t;

static const font_record_t *_font_slot(uint32_t idx)
{
    return (const font_record_t *)(const void *)_slot(idx);
}

static bool _font_check(uint32_t idx, uint32_t *seq)
{
    const font_record_t *rec = _font_slot(idx);
    if (rec->magic != YN_FONT_MAGIC || rec->version != 1U || rec->index > 2U)
        return false;
    if (rec->crc32 != pl_crc32_calc(pl_crc_get_handle(), (const uint8_t *)rec,
                                     offsetof(font_record_t, crc32)))
        return false;
    *seq = rec->seq;
    return true;
}

/* 两类各自按 seq 选最新记录。兼容无序号的 LDI v1，同序号时后一个槽优先。 */
static bool _scan_best(bool font, uint32_t *best_seq, uint32_t *best_slot)
{
    bool have = false;
    *best_seq = 0U;
    *best_slot = 0U;
    for (uint32_t i = 0; i < APP_LDI_INT_CFG_SLOT_COUNT; i++) {
        uint32_t seq;
        bool valid = font ? _font_check(i, &seq) : _rec_check(_slot(i), &seq);
        if (valid && (!have || seq >= *best_seq)) {
            *best_seq = seq;
            *best_slot = i;
            have = true;
        }
    }
    return have;
}

/** @brief 找第一个空槽；找到返回 true 并给出槽号 */
static bool _find_blank(uint32_t *idx)
{
    for (uint32_t i = 0; i < APP_LDI_INT_CFG_SLOT_COUNT; i++) {
        if (_slot_blank(i)) {
            *idx = i;
            return true;
        }
    }
    return false;
}

/* 底层可能只返回请求长度，须逐字节确认记录及其 CRC 均已写入。 */
static bool _write_verified(uint32_t idx, const void *record, uint32_t len)
{
    int32_t ret = dev_storage_write(&g_ldi_int_cfg_flash.me, idx * APP_LDI_INT_CFG_SLOT_SIZE,
                                    record, len);
    return ret == (int32_t)len && memcmp(_slot(idx), record, len) == 0;
}

/* 两条保存路径持同一个保存标志并暂停任务调度，不屏蔽中断。只在写满时擦除。
 * 备份不能指向即将擦除的 Flash。整区擦除或恢复时掉电仍可能丢失配置。 */
static int32_t _append(bool font, const void *record, uint32_t len)
{
    uint32_t idx;
    if (!_find_blank(&idx)) {
        static uint32_t backup[APP_LDI_INT_CFG_SLOT_SIZE / sizeof(uint32_t)];
        uint32_t seq, other;
        uint32_t keep = 0U;
        if (_scan_best(!font, &seq, &other)) {
            if (font) {
                keep = _slot(other)->version == 1U ? sizeof(app_ldi_int_cfg_record_v1_t)
                                                  : sizeof(app_ldi_int_cfg_record_t);
            } else {
                keep = sizeof(font_record_t);
            }
            memcpy(backup, _slot(other), keep);
        }
        if (dev_storage_erase(&g_ldi_int_cfg_flash.me, 0, 0) < 0)
            return -2;
        idx = 0U;
        if (keep) {
            if (!_write_verified(0U, backup, keep))
                return -3;
            idx = 1U;
        }
    }
    return _write_verified(idx, record, len) ? 0 : -3;
}

bool app_ldi_int_cfg_load(app_flash_ldi_cfg_info_t *out)
{
    if (out == nullptr) {
        return false;
    }

    /* 扫描与复制之间不能被字号记录的满区轮转打断。 */
    uint32_t seq, slot;
    vTaskSuspendAll();
    bool valid = _scan_best(false, &seq, &slot);
    if (valid)
        memcpy(out, &_slot(slot)->cfg, sizeof(*out));
    else
        memset(out, 0, sizeof(*out));
    (void)xTaskResumeAll();
    return valid;
}

int32_t app_ldi_int_cfg_save(const app_flash_ldi_cfg_info_t *in)
{
    /* 组包用静态 .bss：196B 记录不落任务栈（ldi_handle_task 栈仅 1KB）。
     * 内部 Flash 无 DMA 约束，但仍不放栈以免挤压既有余量。 */
    static app_ldi_int_cfg_record_t s_out;

    if (in == nullptr)
        return -1;
    if (!_save_enter())
        return -1;

    /* seq = 库内现存最大 seq + 1；库空时从 1 起（seq 回绕到 0 的极端情形
     * 忽略：uint32 全量 4.3e9 次保存才触发一次，且回绕只影响一次排序，CRC
     * 仍保证记录可用）。 */
    uint32_t best_seq;
    uint32_t best_slot;
    vTaskSuspendAll();
    bool have = _scan_best(false, &best_seq, &best_slot);

    memset(&s_out, 0, sizeof(s_out));
    s_out.magic   = APP_LDI_INT_CFG_MAGIC;
    s_out.version = APP_LDI_INT_CFG_VERSION;
    s_out.seq     = (have ? best_seq : 0U) + 1U;
    memcpy(&s_out.cfg, in, sizeof(s_out.cfg));
    s_out.crc32 = pl_crc32_calc(pl_crc_get_handle(), (const uint8_t *)&s_out,
                                (uint32_t)offsetof(app_ldi_int_cfg_record_t, crc32));

    int32_t result = _append(false, &s_out, sizeof(s_out));
    (void)xTaskResumeAll();
    if (result != 0) {
        _save_leave();
        return result;
    }

    /* modules 第二副本（Sector1 空闲区 0x200）：主记录落库成功后同步，供 Sector 11
     * 整扇区擦除窗口掉电后恢复 modules。同值跳过 → 稳态 0 次擦写；副本落盘为
     * 最佳努力（主记录已成功，不因副本失败回滚返回值）。 */
    (void)app_board_net_cfg_ldi_modules_update(in->module_count, in->modules);

    _save_leave();
    return 0;
}

bool app_yn_infor_font_cfg_load(uint8_t *out_font_idx)
{
    if (!out_font_idx)
        return false;
    uint32_t seq, slot;
    vTaskSuspendAll();
    bool valid = _scan_best(true, &seq, &slot);
    if (valid)
        *out_font_idx = (uint8_t)_font_slot(slot)->index;
    (void)xTaskResumeAll();
    return valid;
}

int32_t app_yn_infor_font_cfg_save(uint8_t font_idx)
{
    if (font_idx > 2U || !_save_enter())
        return -1;

    /* 以最近一次落盘值为准，本次运行字号可能仍是上次上电时的值。 */
    uint32_t seq, slot;
    int32_t result = 0;
    vTaskSuspendAll();
    if (!_scan_best(true, &seq, &slot) || _font_slot(slot)->index != font_idx) {
        font_record_t rec = {
            .magic = YN_FONT_MAGIC, .version = 1U, .seq = seq + 1U, .index = font_idx,
        };
        rec.crc32 = pl_crc32_calc(pl_crc_get_handle(), (const uint8_t *)&rec,
                                  offsetof(font_record_t, crc32));
        result = _append(true, &rec, sizeof(rec));
    }
    (void)xTaskResumeAll();
    _save_leave();
    return result;
}
