/// @file selection_stats.h
/// @brief 帧列表选中摘要:首尾时间差与选中帧数(状态栏中间显示)
/// @details 选中 2 行给时间差;多于 2 行给首尾时间差与选中帧数,两项用竖线分隔。
///          多行不标求和符号:点选不连续时首尾跨度不等于逐帧间隔之和。
///          时间来源(NTB / 本地时间)由调用方判定。
#ifndef BPLC_SELECTION_STATS_H
#define BPLC_SELECTION_STATS_H

#include <QItemSelection>
#include <QString>
#include <QtGlobal>

/// @brief 选中范围汇总(按选择区间算,不展开成索引列表)
struct SelectionSpan {
    int count = 0;       ///< 选中行数(区间长度之和)
    int first_row = -1;  ///< 最小行号(无选中为 -1)
    int last_row = -1;   ///< 最大行号(无选中为 -1)
};

/// @brief 汇总选中区间:行数 + 首末行号
/// @details 区间由选择模型维护,互不重叠,长度直接相加即可;整表全选(Ctrl+A)
///          也只有一两个区间,不会为百万行展开百万个 QModelIndex。
SelectionSpan selection_span(const QItemSelection& selection);

/// @brief 时长文本:µs(<1ms 整数)/ms(<1s 三位小数)/s(六位小数),负值带前导 '-'
QString format_span_us(qint64 us);

/// @brief 选中摘要文本
/// @param count 选中帧数(≥2)
/// @param us 首行到末行的时间差(µs)
/// @param use_ntb true 标 NTB,false 标本地时间
/// @details count == 2:"ΔT: 12.345 ms (NTB)";
///          count > 2:"首尾 ΔT: 1.234 s (NTB) | 帧数: 5"
QString selection_span_text(int count, qint64 us, bool use_ntb);

#endif  // BPLC_SELECTION_STATS_H
