/// @file nw_2021_tree.h
/// @brief 南网 NW_2021 协议字段树构建器(IProtocolTreeBuilder 实现)
/// @details 南网双模 2021 报批版的 MPDU Base + 各帧型 FCH 字段树。
///          字段坐标/语义与 NW_2021_Parser 解析结果(MpduInfo)严格一致。
#ifndef BPLC_NW_2021_TREE_H
#define BPLC_NW_2021_TREE_H

#include "protocol_tree_builder.h"
#include "nw_2021_frametype.h"   // FrameType / AckExtType(字段树与解析器共用)

/// 南网 NW_2021 标准版本号(计量自动化系统双模通信技术规范第2部分 表118)
enum class NW_2021_StdVersion : quint8 {
    RESERVED = 0,  ///< 保留
    BPLC     = 1,  ///< 本标准版本号
};

/// 南网 NW_2021 接入指示(计量自动化系统双模通信技术规范第2部分 表117)
enum class NW_2021_ConInd : quint8 {
    RESERVED       = 0,  ///< 保留
    CARRIER_ACCESS = 1,  ///< MPDU 在宽带载波通信接入网络中传输
};

/// 南网 NW_2021 网间协调带宽结束标志(计量自动化系统双模通信技术规范第2部分 表127)
enum class NW_2021_BandSlotEndFlag : quint8 {
    NOT_ENDED = 0,  ///< 上个带宽时隙未结束
    ENDED     = 1,  ///< 上个带宽时隙已经结束
};

/// 南网双模 2021 报批版字段树构建器
class NW_2021_TreeBuilder : public IProtocolTreeBuilder {
public:
    ProtocolVariant variant() const override { return ProtocolVariant::NW_2021; }
    void build(QTreeWidgetItem* root, const PacketEntry& e) override;
};

#endif  // BPLC_NW_2021_TREE_H
