#pragma once

#include "app_yn_infor_proto.h"

/* 探测与解析共用同一入站命令和长度表。只有命令字时 len 传空。 */
bool yn_infor_header_valid(uint8_t code, const uint8_t *len);

/* 文本字段借用 raw 的存储，须在接收下一帧前同步执行。 */
yn_infor_parsed_cmd_t yn_infor_parse_frame(const uint8_t *raw, uint16_t raw_len);
