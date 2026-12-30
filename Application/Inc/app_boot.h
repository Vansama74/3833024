/**
 * @file    app_boot.h
 * @brief   系统启动编排器接口
 *
 * PROGRAM_CODE 为产品程序编码：开机画面与协议版本应答
 */

#pragma once

#define APP_BOOT_STR_IMPL(x) #x
#define APP_BOOT_STR(x)      APP_BOOT_STR_IMPL(x)

#ifndef PROGRAM_CODE
#ifdef PROGRAM_CODE_VALUE
#define PROGRAM_CODE APP_BOOT_STR(PROGRAM_CODE_VALUE)
#else
#define PROGRAM_CODE "9K20111BE0"
#endif
#endif

void app_boot(void);