#ifndef CORE_REG_BITS_H
#define CORE_REG_BITS_H

#include <stdint.h>

struct OperationCtrlBits
{
    uint8_t OP_MODE      : 2;
    uint8_t HEARTBEAT_EN : 1;
    uint8_t DUMP         : 1;
    uint8_t MUTE_RPL     : 1;
    uint8_t VISUAL_EN     : 1;
    uint8_t OPLED_EN      : 1;
    uint8_t ALIVE_EN     : 1;
};


struct ResetDevBits
{
    uint8_t RST_DEF         : 1;
    uint8_t RST_EE          : 1;
    uint8_t SAVE            : 1;
    uint8_t NAME_TO_DEFAULT : 1;
    uint8_t                 : 1;
    uint8_t UPDATE_FIRMWARE : 1;
    uint8_t BOOT_DEF        : 1;
    uint8_t BOOT_EE         : 1;
};

struct ClockConfigBits
{
    uint8_t CLK_REP    : 1;
    uint8_t CLK_GEN    : 1;
    uint8_t            : 1;
    uint8_t REP_ABLE   : 1;
    uint8_t GEN_ABLE   : 1;
    uint8_t            : 1;
    uint8_t CLK_UNLOCK : 1;
    uint8_t CLK_LOCK   : 1;
};

#endif // CORE_REG_BITS_H
