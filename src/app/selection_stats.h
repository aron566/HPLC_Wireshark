/// @file selection_stats.h
/// @brief 帧列表选中摘要:首尾时间差与选中帧数(状态栏中间显示)
/// @details 选中 2 行给首尾时间差;多于 2 行另加选中帧数,两项用竖线分隔并以
///          求和符号 Σ 标识整批汇总。时间来源(NTB / 本地时间)由调用方判定。
#ifndef BPLC_SELECTION_STATS_H
#define BPLC_SELECTION_STATS_H

#include <QString>
#include <QtGlobal>

/// @brief 时长文本:µs(<1ms 整数)/ms(<1s 三位小数)/s(六位小数),负值带前导 '-'
QString format_span_us(qint64 us);

/// @brief 选中摘要文本
/// @param count 选中帧数(≥2)
/// @param us 首行到末行的时间差(µs)
/// @param use_ntb true 标 NTB,false 标本地时间
/// @details count == 2:"ΔT: 12.345 ms (NTB)";
///          count > 2:"Σ ΔT: 1.234 s (NTB) | Σ 帧数: 5"
QString selection_span_text(int count, qint64 us, bool use_ntb);

#endif  // BPLC_SELECTION_STATS_H
