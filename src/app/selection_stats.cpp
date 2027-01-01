/// @file selection_stats.cpp
#include "selection_stats.h"

#include <algorithm>

#include "i18n.h"

namespace {
// 中→英注册(文件级,选中摘要条目)
struct I18nRegSelectionStats {
    I18nRegSelectionStats() {
        trl::register_en("本地时间", "Local time");
        trl::register_en("首尾", "First→last");
        trl::register_en("帧数", "Frames");
    }
} g_i18n_reg_selection_stats;
}  // namespace

SelectionSpan selection_span(const QItemSelection& selection) {
    SelectionSpan s;
    for (const QItemSelectionRange& rg : selection) {
        if (!rg.isValid()) continue;
        s.count += rg.bottom() - rg.top() + 1;
        s.first_row = s.first_row < 0 ? rg.top() : std::min(s.first_row, rg.top());
        s.last_row = std::max(s.last_row, rg.bottom());
    }
    return s;
}

QString format_span_us(qint64 us) {
    const bool neg = us < 0;
    const qint64 au = neg ? -us : us;
    QString v;
    if (au < 1000)          v = QStringLiteral("%1 µs").arg(au);
    else if (au < 1000000)  v = QStringLiteral("%1 ms").arg(au / 1000.0, 0, 'f', 3);
    else                    v = QStringLiteral("%1 s").arg(au / 1000000.0, 0, 'f', 6);
    if (neg) v.prepend(QLatin1Char('-'));
    return v;
}

QString selection_span_text(int count, qint64 us, bool use_ntb) {
    const QString v = format_span_us(us);
    const QString src = use_ntb ? QStringLiteral("NTB") : trl::L("本地时间");
    if (count <= 2) return QStringLiteral("ΔT: %1 (%2)").arg(v, src);
    // 多行:首尾跨度 + 选中帧数。不用 Σ —— 点选不连续时跨度不等于逐帧间隔之和
    return QStringLiteral("%1 ΔT: %2 (%3) | %4: %5")
        .arg(trl::L("首尾"), v, src, trl::L("帧数"))
        .arg(count);
}
