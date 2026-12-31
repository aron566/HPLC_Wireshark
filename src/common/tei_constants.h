/// @file tei_constants.h
/// @brief TEI 角色常量(12bit 域)唯一定义处
/// @details 独立轻量头:bplcframe.h 与拓扑纯逻辑头(topo_anim.h)
///          共用同一份常量,避免 HUD 等处裸写 1/0xFFF 与协议层
///          定义漂移;只依赖 QtGlobal,不引帧结构。
#ifndef BPLC_TEI_CONSTANTS_H
#define BPLC_TEI_CONSTANTS_H

#include <QtGlobal>

/// TEI 相关常量(12bit 域)
constexpr quint16 kTeiCco       = 1;      ///< CCO 的 TEI(南网「TEI固定为1」/ HDC2.0 5.3.3.1 同)
constexpr quint16 kTeiBroadcast = 0xFFF;  ///< 广播报文 TEI(南网「广播报文TEI为0xFFF」/ HDC2.0 5.3.3.1 同)
constexpr quint16 kTeiInvalid   = 0xFFFF; ///< 无效/未分配(⚠️ 本机哨兵,超出 12bit 域,协议无此值)

#endif // BPLC_TEI_CONSTANTS_H
