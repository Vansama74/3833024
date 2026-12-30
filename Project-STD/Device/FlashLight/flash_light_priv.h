/**
 * @file    flash_light_priv.h
 * @brief   黄闪后端绑定（仅 DefaultFL 等实现使用）
 */

#pragma once

#include <stdbool.h>

typedef struct {
    void (*apply)(bool on);
} dev_flash_light_backend_t;

void dev_flash_light_bind(const dev_flash_light_backend_t *be);
