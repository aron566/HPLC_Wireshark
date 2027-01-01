/// @file pending_queue.h
/// @brief 待入表帧队列的上限闸门(导出期间 flush 暂停时防无上限堆积)
/// @details 导出期间 on_flush_buffer 暂停把 pending 帧 append 进模型,
///          实时捕获仍在入队;导出越久队列越长,无上限会把内存吃满。
///          闸门给队列封顶:未满放行,已满丢弃新帧并计数,丢弃数由
///          状态栏 Drop 显示,不静默。纯逻辑,探针可直接覆盖。
#ifndef BPLC_PENDING_QUEUE_H
#define BPLC_PENDING_QUEUE_H

#include <QtGlobal>

/// @brief 待入表队列条目上限(与模型过滤暂存上限同档)
inline constexpr int kMaxPendingEntries = 20000;

/// @brief 入队闸门:按当前队列深度决定放行或丢弃,并累计丢弃数
struct PendingGate {
    qint64 dropped = 0;   ///< 因队列已满被丢弃的帧数(清空时 reset)

    /// @brief 当前深度未达上限放行;已满丢弃并计数
    bool admit(int pending_size) {
        if (pending_size >= kMaxPendingEntries) {
            ++dropped;
            return false;
        }
        return true;
    }

    void reset() { dropped = 0; }
};

#endif  // BPLC_PENDING_QUEUE_H
