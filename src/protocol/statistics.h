/// @file statistics.h
/// @brief 帧类型统计:BEACON/SOF/ACK/COORD × HPLC/HRF
/// @details 内部 QHash<int, qint64> + QMutex,UI 端 500ms 拉一次 snapshot。
///          每帧恰计入一个帧类键(BEACON/SOF/ACK/COORD/OTHER/DROPPED);
///          KEY_MSDU_COMPLETE 是已计帧的附加属性(该帧带完整 MSDU),
///          不是独立帧,总数口径必须排除,否则与分项合计差一个 MSDU 数。
#ifndef BPLC_STATISTICS_H
#define BPLC_STATISTICS_H

#include <QObject>
#include <QHash>
#include <QMutex>

class FrameStatistics : public QObject {
    Q_OBJECT
public:
    enum Key {
        KEY_BEACON_HPLC,
        KEY_BEACON_HRF,
        KEY_SOF_HPLC,
        KEY_SOF_HRF,
        KEY_ACK_HPLC,
        KEY_ACK_HRF,
        KEY_COORD_HPLC,
        KEY_COORD_HRF,
        KEY_OTHER,
        KEY_DROPPED,
        KEY_MSDU_COMPLETE,
        KEY_COUNT
    };
    Q_ENUM(Key)

    explicit FrameStatistics(QObject* parent = nullptr);

    void increment(Key k, qint64 n = 1);
    void reset();

    QHash<int, qint64> snapshot() const;
    /// @brief 帧总数:全部帧类键之和,排除 KEY_MSDU_COMPLETE(见类注)
    qint64 total() const;
    /// @brief 同口径对一份 snapshot 求总数(UI 与分项同源同刻,不另拉)
    static qint64 total_of(const QHash<int, qint64>& counts);

private:
    mutable QMutex   m_mutex;
    QHash<int, qint64> m_counts;
};

#endif  // BPLC_STATISTICS_H
