/// @file inputhistory.h
/// @brief 输入框历史记录纯逻辑模板(终端式上下键回显,运行期上限默认10条)
/// @details 每框独立一份;应用时入栈,重复条目移到最新,空输入不入栈。
///          浏览:上键从最新往旧走(首次上键先存当前草稿),下键往新走,
///          越过最新恢复草稿;两端停住不回绕。持久化只存最后一条,
///          由调用方启动时 seed 注入、应用时经回调落盘,本类不碰配置。
#ifndef BPLC_INPUTHISTORY_H
#define BPLC_INPUTHISTORY_H

#include <QString>
#include <QStringList>

template <int MaxEntries = 10>
class InputHistoryT {
public:
    static constexpr int kMaxEntries = MaxEntries;

    /// @brief 应用一条输入:去空白后为空不入栈;重复先删旧再入栈(移到最新)
    void record(const QString& text) {
        const QString t = text.trimmed();
        if (!t.isEmpty()) {
            m_entries.removeAll(t);
            m_entries.append(t);
            while (m_entries.size() > kMaxEntries) m_entries.removeFirst();
        }
        reset_browse();
    }

    /// @brief 上键:回显更旧一条。current 为框内现文本(首次上键存为草稿)。
    /// @return 是否回显成功(无历史或已到最旧返回 false,文本不变)
    bool previous(const QString& current, QString* out) {
        if (m_entries.isEmpty() || m_index == 0) return false;
        if (m_index == m_entries.size()) m_draft = current;
        --m_index;
        *out = m_entries.at(m_index);
        return true;
    }

    /// @brief 下键:回显更新一条,越过最新恢复草稿。
    /// @return 是否回显成功(未在浏览中返回 false,文本不变)
    bool next(QString* out) {
        if (m_index >= m_entries.size()) return false;
        ++m_index;
        *out = (m_index == m_entries.size()) ? m_draft : m_entries.at(m_index);
        return true;
    }

    /// @brief 手工编辑/应用后回到浏览起点(下次上键从最新开始)
    void reset_browse() {
        m_index = m_entries.size();
        m_draft.clear();
    }

    /// @brief 清空全部条目(跨对话框实例恢复运行期历史前用)
    void clear() { m_entries.clear(); reset_browse(); }
    const QStringList& entries() const { return m_entries; }
    bool browsing() const { return m_index < m_entries.size(); }

private:
    QStringList m_entries;  ///< 旧 → 新
    int m_index = 0;        ///< 浏览位置,size() 表示未浏览(草稿位)
    QString m_draft;        ///< 首次上键前的框内文本,下键越过最新时恢复
};

/// @brief 默认口径:每框最高 10 条
using InputHistory = InputHistoryT<10>;

#endif  // BPLC_INPUTHISTORY_H
