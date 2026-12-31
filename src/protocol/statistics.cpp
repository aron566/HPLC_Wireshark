/// @file statistics.cpp
/// @brief FrameStatistics 实现:按帧类型自增的 QHash<int, qint64>
#include "statistics.h"

FrameStatistics::FrameStatistics(QObject* parent) : QObject(parent) {
    reset();
}

void FrameStatistics::increment(Key k, qint64 n) {
    QMutexLocker lock(&m_mutex);
    m_counts[static_cast<int>(k)] += n;
}

void FrameStatistics::reset() {
    QMutexLocker lock(&m_mutex);
    m_counts.clear();
    for (int i = 0; i < KEY_COUNT; ++i) {
        m_counts[i] = 0;
    }
}

QHash<int, qint64> FrameStatistics::snapshot() const {
    QMutexLocker lock(&m_mutex);
    return m_counts;
}

qint64 FrameStatistics::total_of(const QHash<int, qint64>& counts) {
    qint64 sum = 0;
    for (auto it = counts.begin(); it != counts.end(); ++it) {
        // MSDU 完整数是已计帧的子集属性,计入即与分项合计双计
        if (it.key() == static_cast<int>(KEY_MSDU_COMPLETE)) continue;
        sum += it.value();
    }
    return sum;
}

qint64 FrameStatistics::total() const {
    QMutexLocker lock(&m_mutex);
    return total_of(m_counts);
}
