#pragma once

#include "app_yn_infor_proto.h"

bool yn_infor_font_cfg_load(void);
int yn_infor_execute_cmd(channel_t *ch, const yn_infor_parsed_cmd_t *cmd);
