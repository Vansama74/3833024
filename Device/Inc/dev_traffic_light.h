/**
 * @file    dev_traffic_light.h
 * @brief   车道通行灯多灯位设备抽象（红 / 绿 / 左右箭）
 */

#ifndef DEV_TRAFFIC_LIGHT_H
#define DEV_TRAFFIC_LIGHT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DEV_TL_RED         = 1U << 0, /**< 红灯 / 红叉（车道关闭，安全默认态） */
    DEV_TL_GREEN       = 1U << 1, /**< 绿灯 / 绿箭（通行） */
    DEV_TL_ARROW_LEFT  = 1U << 2, /**< 左下箭头灯 */
    DEV_TL_ARROW_RIGHT = 1U << 3, /**< 右下箭头灯 */
} dev_tl_lamp_t;

#define DEV_TL_ASPECT_MASK \
    ((uint32_t)(DEV_TL_RED | DEV_TL_GREEN | DEV_TL_ARROW_LEFT | DEV_TL_ARROW_RIGHT))

typedef struct dev_traffic_light dev_traffic_light_t;

typedef struct dev_traffic_light_ops {
    void (*apply)(dev_traffic_light_t *dev, uint32_t mask);
} dev_traffic_light_ops_t;

struct dev_traffic_light {
    const dev_traffic_light_ops_t *ops;
    uint32_t                       capability;       /**< 后端支持的 DEV_TL_* 位或 */
    uint32_t                       off_state;        /**< apply(0) 后的逻辑态；单线后端填 DEV_TL_RED，干接点填 0 */
    uint16_t                       switch_delay_ms;  /**< 态势切换全灭死区（ms） */
};

/** 仅后端在 hw_dev_initcall 注册一次，上电直接给出红灯。 */
void                 dev_traffic_light_register(dev_traffic_light_t *dev);
dev_traffic_light_t *dev_traffic_light_get(void);

/** 仅普通任务调用。按能力过滤后红、绿、左、右依次优先，0 选择后端的全灭态。 */
bool                 dev_traffic_light_apply(uint32_t mask);
/** 开启一个灯位会替换原态，关闭只影响指定灯位。切换干接点可能阻塞。 */
bool                 dev_traffic_light_set(uint32_t lamp, bool on);
uint32_t             dev_traffic_light_capability(void);
/** 已输出的灯位，干接点死区内为 0，不代表机械触点反馈。 */
uint32_t             dev_traffic_light_state(void);

#endif /* DEV_TRAFFIC_LIGHT_H */
