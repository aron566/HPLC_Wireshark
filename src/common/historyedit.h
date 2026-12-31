/// @file historyedit.h
/// @brief 带终端式历史记录的输入框模板(上下键回显,回车/按钮应用时入栈)
/// @details 公共接口四处复用:主界面显示过滤器、跳转帧号、TOPO 搜索
///          (TEI/MAC 与路由筛选)、插件市场搜索。运行期历史只存内存
///          (上限默认 10 条);持久化只存最后一条——启动时 seed_history()
///          注入种子,应用时经 set_on_commit() 回调落盘,更早的重启后失效。
#ifndef BPLC_HISTORYEDIT_H
#define BPLC_HISTORYEDIT_H

#include <QKeyEvent>
#include <QLineEdit>
#include <functional>
#include "inputhistory.h"

template <typename Base = QLineEdit, int MaxEntries = 10>
class HistoryEdit : public Base {
public:
    explicit HistoryEdit(QWidget* parent = nullptr) : Base(parent) {
        // 手工编辑后浏览位置复位:下次上键从最新一条开始(终端同款)
        QObject::connect(this, &Base::textEdited, this,
                         [this](const QString&) { m_history.reset_browse(); });
    }

    /// @brief 应用当前输入时调用:入栈(去重、上限、空不入)并回调落盘最后一条
    void record_current() {
        m_history.record(this->text());
        const QString t = this->text().trimmed();
        if (m_on_commit && !t.isEmpty()) m_on_commit(t);
    }
    /// @brief 启动注入持久化的最后一条作历史种子(空忽略,不触发回调)
    void seed_history(const QString& last) { m_history.record(last); }
    /// @brief 恢复运行期全部历史(旧到新;对话框每次重建时由持有方回注,保住上限 10 条)
    void seed_history_entries(const QStringList& entries) {
        m_history.clear();
        for (const QString& e : entries) m_history.record(e);
    }
    /// @brief 应用落盘回调:参数为去空白后的最后一条
    void set_on_commit(std::function<void(const QString&)> cb) {
        m_on_commit = std::move(cb);
    }
    /// @brief 实时搜索框:回车即应用入栈(输入过程已实时生效)
    void commit_on_enter() {
        QObject::connect(this, &Base::returnPressed, this,
                         [this] { record_current(); });
    }
    const InputHistoryT<MaxEntries>& history() const { return m_history; }

protected:
    void keyPressEvent(QKeyEvent* event) override {
        QString recalled;
        bool handled = false;
        if (event->key() == Qt::Key_Up) {
            handled = m_history.previous(this->text(), &recalled);
        } else if (event->key() == Qt::Key_Down) {
            handled = m_history.next(&recalled);
        }
        if (handled) {
            this->setText(recalled);  // textChanged 照常发,实时搜索随回显应用
            this->setCursorPosition(static_cast<int>(recalled.size()));
            event->accept();
            return;
        }
        // 无历史/已到端点时上下键照常交给基类(光标移动等默认行为)
        Base::keyPressEvent(event);
    }

private:
    InputHistoryT<MaxEntries> m_history;
    std::function<void(const QString&)> m_on_commit;
};

/// @brief 默认口径:QLineEdit + 上限 10 条
using HistoryLineEdit = HistoryEdit<QLineEdit, 10>;

#endif  // BPLC_HISTORYEDIT_H
