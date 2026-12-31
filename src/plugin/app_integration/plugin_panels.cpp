/// @file plugin_panels.cpp
/// @brief 插件功能界面实现
#include "plugin_panels.h"

#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTableWidget>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <chrono>

#include "i18n.h"
#include "../../app/toolbaricons.h"  // 彩色多色字体图标(与主工具栏同风格)

void register_plugin_panel_i18n() {
    static bool done = false;
    if (done) return;
    done = true;
    trl::register_en("插件", "Plugins");
    trl::register_en("插件(&G)", "Plugins(&G)");
    trl::register_en("插件目录(&D)...", "Plugin directory(&D)...");
    trl::register_en("插件市场(&M)...", "Plugin marketplace(&M)...");
    trl::register_en("显示插件面板", "Show plugin panel");
    trl::register_en("接受", "Accept");
    trl::register_en("拒绝", "Reject");
    trl::register_en("生成报表", "Generate report");
    trl::register_en("正在生成...", "Generating...");
    trl::register_en("帧号", "Frame #");
    trl::register_en("告警", "Alarm");
    trl::register_en("值", "Value");
    trl::register_en("等待插件数据...", "Waiting for plugin data...");
    trl::register_en("插件加载失败", "Plugin load failed");
}

// =====================================================================
// PluginPanel 基类
// =====================================================================
PluginPanel::PluginPanel(PluginManager* manager, const PluginLoadedInfo& info,
                         QWidget* parent)
    : QWidget(parent), m_manager(manager), m_info(info) {
    register_plugin_panel_i18n();
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 6, 6, 6);
    // 统计条:插件面板图标 + 接受/拒绝计数,圆角标题条同全局风格
    auto* stats_row = new QHBoxLayout();
    stats_row->setContentsMargins(0, 0, 0, 0);
    stats_row->setSpacing(6);
    auto* stats_icon = new QLabel(this);
    stats_icon->setPixmap(toolbar_icons::render(ToolbarIcon::PluginPanel, 18));
    stats_icon->setFixedSize(18, 18);
    stats_row->addWidget(stats_icon);
    m_stats = new QLabel(this);
    m_stats->setProperty("panelTitle", true);
    m_stats->setTextInteractionFlags(Qt::TextSelectableByMouse);
    stats_row->addWidget(m_stats, 1);
    outer->addLayout(stats_row);
    m_body = new QVBoxLayout();
    outer->addLayout(m_body, 1);
    on_plugin_stats(info.plugin_id, 0, 0);
    connect(m_manager, &PluginManager::plugin_stats,
            this, &PluginPanel::on_plugin_stats, Qt::QueuedConnection);
}

void PluginPanel::on_plugin_stats(const QString& pid, qint64 accept,
                                  qint64 reject) {
    if (pid != m_info.plugin_id || !m_stats) return;
    m_stats->setText(QStringLiteral("%1: %2  %3: %4")
                         .arg(trl::L("接受")).arg(accept)
                         .arg(trl::L("拒绝")).arg(reject));
}

// =====================================================================
// TopoPluginPanel
// =====================================================================
TopoPluginPanel::TopoPluginPanel(PluginManager* manager,
                                 const PluginLoadedInfo& info, QWidget* parent)
    : PluginPanel(manager, info, parent) {
    m_view = new QLabel(this);
    m_view->setProperty("canvasFrame", true);  // 图片区圆角外框
    m_view->setAlignment(Qt::AlignCenter);
    m_view->setMinimumSize(200, 150);
    m_view->setText(trl::L("等待插件数据..."));
    m_view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_view->setMouseTracking(true);  // hover 悬浮需要
    m_view->installEventFilter(this);
    body_layout()->addWidget(m_view, 1);

    // 插件主动请求重绘(RequestRedraw 经 manager 信号):拉一帧新的
    connect(m_manager, &PluginManager::render_redraw_requested, this,
            [this](const QString& pid) {
                if (pid == m_info.plugin_id) on_refresh_tick();
            });
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &TopoPluginPanel::on_refresh_tick);
    m_timer->start(800);
}

void TopoPluginPanel::on_refresh_tick() {
    if (!isVisible()) return;
    refresh_now();
}

void TopoPluginPanel::refresh_now() {
    if (m_render_in_flight) return;  // 在途守卫:慢渲染不叠发排队
    const qint64 now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    if (now_ms < m_render_retry_after_ms) return;  // 失败退避期内不重拉
    const int w = qBound(64, qMax(m_view->width(), 200), 1600);
    const int h = qBound(48, qMax(m_view->height(), 150), 1200);
    // 渲染经 manager IPC 异步请求(host 进程绘制回 PNG),GUI 不阻塞;
    // 失败/超时保留旧图(on_render_ready 空图口径)
    m_render_in_flight = true;
    const quint64 seq = m_manager->request_render_async(
        m_info.plugin_id, w, h, this,
        [this](quint64, bool ok, const QImage& img) {
            m_render_in_flight = false;
            on_render_ready(m_info.plugin_id, ok ? img : QImage());
        });
    if (seq == 0) m_render_in_flight = false;  // 被有界守卫丢弃/未就绪
}

void TopoPluginPanel::on_render_ready(const QString& pid, const QImage& img) {
    if (pid != m_info.plugin_id) return;
    if (img.isNull()) {
        // 空图:渲染失败/超时。指数退避后由定时器重拉,不立即重拉
        // 形成忙循环;退避 800ms 起、翻倍、上限 30s,成功清零。
        if (m_view->pixmap().isNull())
            m_view->setText(trl::L("等待插件数据..."));
        const qint64 backoff_ms =
            qMin<qint64>(30000, 800LL << qMin(m_render_fail_streak, 5));
        ++m_render_fail_streak;
        m_render_retry_after_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count() +
            backoff_ms;
        return;
    }
    m_render_fail_streak = 0;
    m_render_retry_after_ms = 0;
    m_img_size = img.size();
    m_view->setPixmap(QPixmap::fromImage(img).scaled(
        m_view->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

/// @brief 视图坐标 → 插件渲染图像坐标(与 setPixmap 的 KeepAspectRatio 一致)
QPoint TopoPluginPanel::to_image_pos(const QPoint& view_pt) const {
    if (m_img_size.isEmpty() || m_view->pixmap().isNull())
        return QPoint(-1, -1);
    const QSize vs = m_view->size();
    const QSize ps = m_img_size.scaled(vs, Qt::KeepAspectRatio);
    const int ox = (vs.width() - ps.width()) / 2;
    const int oy = (vs.height() - ps.height()) / 2;
    const int px = view_pt.x() - ox;
    const int py = view_pt.y() - oy;
    if (px < 0 || py < 0 || px >= ps.width() || py >= ps.height())
        return QPoint(-1, -1);  // 落在留白区
    return QPoint(px * m_img_size.width() / ps.width(),
                  py * m_img_size.height() / ps.height());
}

void TopoPluginPanel::forward_graphics_event(GraphicsEventType type,
                                             const QPoint& view_pt,
                                             int button, int delta_y) {
    GraphicsEvent e;
    e.type = type;
    const QPoint ip = to_image_pos(view_pt);
    e.x = ip.x();
    e.y = ip.y();
    e.button = button;
    e.delta_y = delta_y;
    e.width = m_img_size.width();
    e.height = m_img_size.height();
    m_manager->send_graphics_event_async(
        m_info.plugin_id, e, this,
        [this](quint64, bool ok, bool needs_redraw) {
            if (ok && needs_redraw) on_refresh_tick();
        });
}

bool TopoPluginPanel::eventFilter(QObject* obj, QEvent* ev) {
    if (obj == m_view && m_manager) {
        switch (ev->type()) {
        case QEvent::MouseMove: {
            const auto* me = static_cast<QMouseEvent*>(ev);
            forward_graphics_event(GraphicsEventType::MouseMove, me->pos(),
                                   0, 0);
            break;
        }
        case QEvent::MouseButtonPress: {
            const auto* me = static_cast<QMouseEvent*>(ev);
            forward_graphics_event(GraphicsEventType::MousePress, me->pos(),
                                   static_cast<int>(me->button()), 0);
            break;
        }
        case QEvent::MouseButtonRelease: {
            const auto* me = static_cast<QMouseEvent*>(ev);
            forward_graphics_event(GraphicsEventType::MouseRelease, me->pos(),
                                   static_cast<int>(me->button()), 0);
            break;
        }
        case QEvent::MouseButtonDblClick: {
            const auto* me = static_cast<QMouseEvent*>(ev);
            forward_graphics_event(GraphicsEventType::MouseDblClick, me->pos(),
                                   static_cast<int>(me->button()), 0);
            break;
        }
        case QEvent::Wheel: {
            const auto* we = static_cast<QWheelEvent*>(ev);
            forward_graphics_event(GraphicsEventType::Wheel,
                                   we->position().toPoint(), 0,
                                   we->angleDelta().y());
            break;
        }
        case QEvent::Leave:
            forward_graphics_event(GraphicsEventType::Leave, QPoint(-1, -1),
                                   0, 0);
            break;
        default:
            break;
        }
    }
    return PluginPanel::eventFilter(obj, ev);
}

// =====================================================================
// ReplayPluginPanel
// =====================================================================
ReplayPluginPanel::ReplayPluginPanel(PluginManager* manager,
                                     const PluginLoadedInfo& info,
                                     QWidget* parent)
    : PluginPanel(manager, info, parent),
      m_func(info.panel_function.isEmpty() ? QStringLiteral("get_replay_data")
                                           : info.panel_function) {
    m_text = new QPlainTextEdit(this);
    m_text->setReadOnly(true);
    m_text->setPlaceholderText(trl::L("等待插件数据..."));
    QFont f = m_text->font();
    f.setFamily(QStringLiteral("monospace"));
    m_text->setFont(f);
    body_layout()->addWidget(m_text, 1);

    connect(m_manager, &PluginManager::text_ready,
            this, &ReplayPluginPanel::on_text_ready, Qt::QueuedConnection);
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &ReplayPluginPanel::on_refresh_tick);
    m_timer->start(1000);
    on_refresh_tick();
}

namespace {
qint64 panel_steady_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
}  // namespace

void ReplayPluginPanel::on_refresh_tick() {
    if (!isVisible()) return;
    const qint64 now_ms = panel_steady_ms();
    // 看门狗:请求被有界守卫静默丢弃时无 text_ready 回来,在途标志
    // 不能永久卡死面板(manager 文本超时 5 s,7 s 未回即视为丢弃)
    if (m_text_in_flight && now_ms - m_text_sent_ms > 7000)
        m_text_in_flight = false;
    if (m_text_in_flight) return;  // 在途守卫不叠发
    if (now_ms < m_text_retry_after_ms) return;  // 失败退避期内不拉
    m_text_in_flight = true;
    m_text_sent_ms = now_ms;
    m_manager->request_text(m_info.plugin_id, m_func);
}

void ReplayPluginPanel::refresh_now() {
    if (m_text_in_flight) return;
    m_text_in_flight = true;
    m_text_sent_ms = panel_steady_ms();
    m_manager->request_text(m_info.plugin_id, m_func);
}

void ReplayPluginPanel::on_text_ready(const QString& pid, const QString& func,
                                      const QString& text) {
    if (pid != m_info.plugin_id || func != m_func) return;
    m_text_in_flight = false;
    if (text.startsWith(QStringLiteral("ERROR:"))) {
        // 失败退避(旧 host 不识文本请求时不每秒刷 ERROR):2 s 起
        // 翻倍、上限 30 s,与 manager 侧退避同口径;成功清零
        const qint64 backoff_ms =
            qMin<qint64>(30000, 2000LL << qMin(m_text_fail_streak, 4));
        ++m_text_fail_streak;
        m_text_retry_after_ms = panel_steady_ms() + backoff_ms;
    } else {
        m_text_fail_streak = 0;
        m_text_retry_after_ms = 0;
    }
    // 保持滚动位置:只在内容变化时更新
    if (m_text->toPlainText() != text) {
        const int sb = m_text->verticalScrollBar()->value();
        m_text->setPlainText(text);
        m_text->verticalScrollBar()->setValue(sb);
    }
}

// =====================================================================
// DiagPluginPanel
// =====================================================================
DiagPluginPanel::DiagPluginPanel(PluginManager* manager,
                                 const PluginLoadedInfo& info, QWidget* parent)
    : PluginPanel(manager, info, parent) {
    m_table = new QTableWidget(this);
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels(
        {trl::L("帧号"), trl::L("告警"), trl::L("值")});
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->verticalHeader()->setVisible(false);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    body_layout()->addWidget(m_table, 1);

    connect(m_manager, &PluginManager::diag_alarms,
            this, &DiagPluginPanel::on_diag_alarms, Qt::QueuedConnection);
}

void DiagPluginPanel::on_diag_alarms(const QString& pid,
                                     const QList<PluginDiagAlarm>& alarms) {
    if (pid != m_info.plugin_id) return;
    m_table->setUpdatesEnabled(false);
    for (const auto& a : alarms) {
        const int row = m_table->rowCount();
        m_table->insertRow(row);
        m_table->setItem(row, 0, new QTableWidgetItem(QString::number(a.frame_no)));
        m_table->setItem(row, 1, new QTableWidgetItem(a.name));
        m_table->setItem(row, 2, new QTableWidgetItem(a.value));
    }
    // 上限 2000 行,超限从顶部丢弃
    while (m_table->rowCount() > 2000)
        m_table->removeRow(0);
    m_table->setUpdatesEnabled(true);
    if (!alarms.isEmpty())
        m_table->scrollToBottom();
}

// =====================================================================
// ReportPluginPanel
// =====================================================================
ReportPluginPanel::ReportPluginPanel(PluginManager* manager,
                                     const PluginLoadedInfo& info,
                                     QWidget* parent)
    : PluginPanel(manager, info, parent),
      m_func(info.panel_function.isEmpty() ? QStringLiteral("get_report")
                                           : info.panel_function) {
    m_btn = new QPushButton(trl::L("生成报表"), this);
    m_btn->setIcon(toolbar_icons::icon(ToolbarIcon::Export));
    m_btn->setIconSize(QSize(18, 18));
    m_btn->setProperty("primaryButton", true);  // 主操作强调色同市场安装按钮
    connect(m_btn, &QPushButton::clicked, this, &ReportPluginPanel::on_generate);
    body_layout()->addWidget(m_btn);
    m_text = new QTextEdit(this);
    m_text->setReadOnly(true);
    m_text->setPlaceholderText(trl::L("等待插件数据..."));
    body_layout()->addWidget(m_text, 1);

    connect(m_manager, &PluginManager::text_ready,
            this, &ReportPluginPanel::on_text_ready, Qt::QueuedConnection);
}

void ReportPluginPanel::on_generate() {
    m_btn->setEnabled(false);
    m_btn->setText(trl::L("正在生成..."));
    m_manager->request_text(m_info.plugin_id, m_func);
    // 看门狗:请求被有界守卫静默丢弃时无 text_ready,按钮不能永久
    // 卡在生成中(manager 文本超时 5 s,7 s 未回即恢复可点)
    QTimer::singleShot(7000, this, [this]() {
        if (!m_btn->isEnabled()) {
            m_btn->setEnabled(true);
            m_btn->setText(trl::L("生成报表"));
        }
    });
}

void ReportPluginPanel::generate_now() {
    on_generate();
}

void ReportPluginPanel::on_text_ready(const QString& pid, const QString& func,
                                      const QString& text) {
    if (pid != m_info.plugin_id || func != m_func) return;
    m_text->setPlainText(text);
    m_btn->setEnabled(true);
    m_btn->setText(trl::L("生成报表"));
}

// =====================================================================
// StatsPluginPanel
// =====================================================================
StatsPluginPanel::StatsPluginPanel(PluginManager* manager,
                                   const PluginLoadedInfo& info,
                                   QWidget* parent)
    : PluginPanel(manager, info, parent) {
    auto* lab = new QLabel(this);
    lab->setProperty("panelNote", true);
    lab->setWordWrap(true);
    lab->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lab->setText(info.description.isEmpty() ? info.plugin_id : info.description);
    body_layout()->addWidget(lab);
    body_layout()->addStretch(1);
}

// =====================================================================
PluginPanel* create_plugin_panel(PluginManager* manager,
                                 const PluginLoadedInfo& info, QWidget* parent) {
    const QString p = info.panel.toLower();
    if (p == QLatin1String("topo"))   return new TopoPluginPanel(manager, info, parent);
    if (p == QLatin1String("replay")) return new ReplayPluginPanel(manager, info, parent);
    if (p == QLatin1String("diag"))   return new DiagPluginPanel(manager, info, parent);
    if (p == QLatin1String("report")) return new ReportPluginPanel(manager, info, parent);
    return new StatsPluginPanel(manager, info, parent);
}
