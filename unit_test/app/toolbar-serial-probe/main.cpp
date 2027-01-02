/// @file main.cpp
/// @brief 工具栏彩色多色字体图标 + 串口拔插差集/防抖 + 主题控件面探针
/// @details 图标:子集字体加载、每枚举渲染非空且至少两色、禁用转灰降透明、
///          On 态与 Off 不同、多倍图齐全。菜单/插件面板/市场按钮等控件
///          多为按真实口径复刻的渲染样本,只证主题 QSS 与图标在该类控件
///          上画得对,不证真实对象挂了图标;真实接线另行断言:MCP 与
///          报文封装菜单链真实启动器源码实例化,主窗口/市场/插件面板
///          读真实源码断言接线行存在,漏挂即红。串口:假快照喂差集与
///          防抖状态机(基线不报/单次变化不报/连续两次一致才报/抖动
///          回退清待确认/描述变化不算拔插/同报增删)。
///          计数钉在 probe_suite.sh。
#include <QApplication>
#include <QImage>
#include <QSet>
#include <QFrame>
#include <QSplitter>
#include <QTableWidget>
#include <QTreeWidget>
#include <QHeaderView>
#include <QWidget>
#include <QMainWindow>
#include <QDockWidget>
#include <QLabel>
#include <QComboBox>
#include <QCheckBox>
#include <QDateTimeEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSlider>
#include <QToolButton>
#include <QToolBar>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QAction>
#include <QVBoxLayout>
#include <QTabWidget>
#include <QHBoxLayout>
#include <QFile>
#include <QMouseEvent>
#include <QPainterPath>
#include <QRegion>
#include <cmath>
#include <cstdio>

#include <QProxyStyle>

#include <oclero/qlementine/style/QlementineStyle.hpp>

#include "appconfig.h"
#include "frame_wrap_launcher.h"
#include "mcp_launcher.h"
#include "serialwatch.h"
#include "statistics.h"
#include "app_theme.h"
#include "toolbaricons.h"
#include "topo_hud_palette.h"

namespace {
int g_checks = 0;
int g_failures = 0;

void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL %s\n", what);
    }
}

/// @brief 不透明像素数与量化后 distinct 颜色数(抗锯齿中间色按高 4 位量化)
void image_stats(const QImage& img, int* opaque, int* colors, qint64* alpha_sum) {
    QSet<QRgb> seen;
    *opaque = 0;
    *alpha_sum = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            *alpha_sum += qAlpha(px);
            if (qAlpha(px) < 200) continue;
            ++*opaque;
            seen.insert(qRgb(qRed(px) >> 4, qGreen(px) >> 4, qBlue(px) >> 4));
        }
    }
    *colors = int(seen.size());
}

bool is_gray(const QImage& img) {
    for (int y = 0; y < img.height(); ++y)
        for (int x = 0; x < img.width(); ++x) {
            const QRgb px = img.pixel(x, y);
            if (qAlpha(px) == 0) continue;
            if (qRed(px) != qGreen(px) || qGreen(px) != qBlue(px)) return false;
        }
    return true;
}

SerialPortEntry port(const char* name, const char* desc = "") {
    return {QString::fromLatin1(name), QString::fromUtf8(desc)};
}
}  // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    // ---- 图标字体 ----
    check(toolbar_icons::font_loaded(), "icon font loaded");
    check(toolbar_icons::font_family() == QStringLiteral("Material Icons"),
          "icon font family is Material Icons");

    const ToolbarIcon all[] = {
        ToolbarIcon::Start, ToolbarIcon::Stop, ToolbarIcon::Pause,
        ToolbarIcon::Clear, ToolbarIcon::Export, ToolbarIcon::Settings,
        ToolbarIcon::Topology, ToolbarIcon::AutoFit, ToolbarIcon::Apply,
        ToolbarIcon::Goto, ToolbarIcon::Update, ToolbarIcon::StarLayout,
        ToolbarIcon::Install, ToolbarIcon::Uninstall, ToolbarIcon::Reload,
        ToolbarIcon::Refresh, ToolbarIcon::InstallFile, ToolbarIcon::Close,
        ToolbarIcon::Save, ToolbarIcon::Readme, ToolbarIcon::EnvVar,
        ToolbarIcon::CaptureMenu, ToolbarIcon::AnalyzeMenu,
        ToolbarIcon::ToolsMenu, ToolbarIcon::McpMenu, ToolbarIcon::HelpMenu,
        ToolbarIcon::PluginMenu, ToolbarIcon::Timeline,
        ToolbarIcon::ScopeDetached, ToolbarIcon::FrameWrap,
        ToolbarIcon::McpAdmin, ToolbarIcon::CopyPrompt, ToolbarIcon::About,
        ToolbarIcon::PluginDir, ToolbarIcon::PluginMarket,
        ToolbarIcon::PluginPanel,
    };
    for (const ToolbarIcon which : all) {
        const QImage normal = toolbar_icons::render(which, 64).toImage();
        int opaque = 0, colors = 0;
        qint64 alpha_sum = 0;
        image_stats(normal, &opaque, &colors, &alpha_sum);
        check(opaque > 64 * 64 / 20, "icon renders non-empty");
        check(colors >= 2, "icon renders at least two colors");
        const QImage disabled =
            toolbar_icons::render(which, 64, QIcon::Disabled).toImage();
        int d_opaque = 0, d_colors = 0;
        qint64 d_alpha_sum = 0;
        image_stats(disabled, &d_opaque, &d_colors, &d_alpha_sum);
        check(is_gray(disabled) && d_alpha_sum < alpha_sum,
              "disabled icon is gray and fainter");
    }
    // On(选中)态与 Off 不同(琥珀描边底)
    check(toolbar_icons::render(ToolbarIcon::Pause, 48, QIcon::Normal, QIcon::On)
                  .toImage()
              != toolbar_icons::render(ToolbarIcon::Pause, 48).toImage(),
          "pause On state differs from Off");
    // QIcon 多倍图齐全且可取
    const QIcon start = toolbar_icons::icon(ToolbarIcon::Start);
    check(!start.pixmap(QSize(16, 16)).isNull(), "icon has 16px pixmap");
    check(!start.pixmap(QSize(32, 32)).isNull(), "icon has 32px pixmap");
    check(!start.pixmap(QSize(64, 64), QIcon::Disabled).isNull(),
          "icon has 64px disabled pixmap");

    // ---- 菜单栏图标渲染(复刻样本,非真实接线):按真实菜单结构自建
    //      六个顶层菜单与子菜单动作并自挂图标,只证深浅主题下菜单栏
    //      与下拉渲染出彩色图标列(勾选动作亦然);真实对象是否漏挂
    //      由下方真实启动器实例化与源码接线断言覆盖 ----
    {
        struct MenuSpec {
            const char* title;
            ToolbarIcon menu_icon;
            QList<QPair<const char*, ToolbarIcon>> actions;
        };
        const QList<MenuSpec> specs = {
            {"Capture", ToolbarIcon::CaptureMenu,
             {{"Start", ToolbarIcon::Start}, {"Stop", ToolbarIcon::Stop},
              {"Pause", ToolbarIcon::Pause}, {"Clear", ToolbarIcon::Clear},
              {"Export", ToolbarIcon::Export}}},
            {"Analyze", ToolbarIcon::AnalyzeMenu,
             {{"Apply Filter", ToolbarIcon::Apply},
              {"Channel Timeline", ToolbarIcon::Timeline},
              {"Scope Detached", ToolbarIcon::ScopeDetached}}},
            {"Tools", ToolbarIcon::ToolsMenu,
             {{"Frame Wrap", ToolbarIcon::FrameWrap}}},
            {"MCP", ToolbarIcon::McpMenu,
             {{"Start MCP Server", ToolbarIcon::Start},
              {"Stop MCP Server", ToolbarIcon::Stop},
              {"Open MCP Admin Page", ToolbarIcon::McpAdmin},
              {"Copy Agent Prompt", ToolbarIcon::CopyPrompt}}},
            {"Help", ToolbarIcon::HelpMenu,
             {{"Check for Updates", ToolbarIcon::Update},
              {"About", ToolbarIcon::About}}},
            {"Plugins", ToolbarIcon::PluginMenu,
             {{"Plugin Directory", ToolbarIcon::PluginDir},
              {"Plugin Marketplace", ToolbarIcon::PluginMarket},
              {"Show Plugin Panel", ToolbarIcon::PluginPanel}}},
        };
        auto icon_opaque = [&](const QIcon& icon) {
            int opaque = 0, colors = 0;
            qint64 alpha_sum = 0;
            image_stats(icon.pixmap(QSize(32, 32)).toImage(),
                        &opaque, &colors, &alpha_sum);
            return !icon.isNull() && opaque > 32 * 32 / 20 && colors >= 2;
        };
        auto colored_ink = [](const QImage& img, const QRect& r) {
            for (int y = qMax(0, r.top()); y <= r.bottom() && y < img.height(); ++y)
                for (int x = qMax(0, r.left()); x <= r.right() && x < img.width(); ++x) {
                    const QRgb px = img.pixel(x, y);
                    const int hi = qMax(qRed(px), qMax(qGreen(px), qBlue(px)));
                    const int lo = qMin(qRed(px), qMin(qGreen(px), qBlue(px)));
                    if (qAlpha(px) > 200 && hi - lo > 60) return true;
                }
            return false;
        };
        for (const char* name : {"dark", "light"}) {
            theme::apply(QString::fromLatin1(name));
            QMainWindow mw;
            QList<QAction*> top_actions;
            QList<QMenu*> menus;
            for (const MenuSpec& spec : specs) {
                QMenu* menu = mw.menuBar()->addMenu(
                    QString::fromLatin1(spec.title));
                menu->setIcon(toolbar_icons::icon(spec.menu_icon));
                for (const auto& entry : spec.actions) {
                    QAction* act = menu->addAction(
                        QString::fromLatin1(entry.first));
                    act->setIcon(toolbar_icons::icon(entry.second));
                }
                menus << menu;
                top_actions << menu->menuAction();
            }
            // 勾选/禁用态与真实菜单同口径:暂停/时间轴/独立展开/插件面板
            // 可勾选(时间轴已勾),MCP 停止未启动时禁用
            menus.at(0)->actions().at(2)->setCheckable(true);
            menus.at(1)->actions().at(1)->setCheckable(true);
            menus.at(1)->actions().at(1)->setChecked(true);
            menus.at(1)->actions().at(2)->setCheckable(true);
            menus.at(3)->actions().at(1)->setEnabled(false);
            menus.at(5)->actions().at(2)->setCheckable(true);
            if (QLatin1String(name) == QLatin1String("dark")) {
                for (QMenu* menu : menus) {
                    check(icon_opaque(menu->menuAction()->icon()),
                          "top menu action icon non-empty multicolor");
                    for (QAction* act : menu->actions())
                        check(icon_opaque(act->icon()),
                              "submenu action icon non-empty multicolor");
                }
            }
            mw.setCentralWidget(new QWidget(&mw));
            mw.resize(900, 220);
            mw.show();
            app.processEvents();
            const QImage bar_img = mw.grab().toImage();
            for (QAction* act : top_actions) {
                const QRect g = mw.menuBar()->actionGeometry(act);
                check(colored_ink(bar_img,
                                  QRect(g.left() + 2, g.center().y() - 9,
                                        28, 18)),
                      "menu bar renders colored icon left of title");
                // 原生菜单栏有图标只画图标不画文字:条目宽须容下图标加
                // 标题(代理样式),只剩图标宽(约 36)即标题被吞
                check(g.width() > 60,
                      "menu bar item width fits icon plus title text");
            }
            // 激活态(菜单打开时)条目同样图标加标题:深色通用条目选中
            // 规则曾拦截激活条目绘制只剩图标,标题区须有文字墨
            mw.menuBar()->setActiveAction(menus.at(4)->menuAction());
            app.processEvents();
            {
                const QImage active_img = mw.grab().toImage();
                const QRect g = mw.menuBar()->actionGeometry(
                    menus.at(4)->menuAction());
                const QRgb bg = QLatin1String(name) == QLatin1String("dark")
                    ? qRgb(0x34, 0x67, 0x92) : qRgb(0xD9, 0xE9, 0xF8);
                bool text_ink = false;
                for (int y = g.center().y() - 8; y <= g.center().y() + 8; ++y)
                    for (int x = g.left() + 34; x < g.right() - 4; ++x) {
                        const QRgb px = active_img.pixel(x, y);
                        if (qAbs(qRed(px) - qRed(bg))
                                + qAbs(qGreen(px) - qGreen(bg))
                                + qAbs(qBlue(px) - qBlue(bg)) > 120)
                            text_ink = true;
                    }
                check(text_ink && colored_ink(
                          active_img,
                          QRect(g.left() + 2, g.center().y() - 9, 28, 18)),
                      "active menu bar item renders icon plus title");
            }
            mw.menuBar()->setActiveAction(nullptr);
            // 下拉:勾选已勾/未勾动作图标列都有彩色墨(图标不被勾选框吞掉)
            QMenu* analyze = menus.at(1);
            analyze->popup(QPoint(80, 80));
            app.processEvents();
            const QImage menu_img = analyze->grab().toImage();
            for (int i = 1; i <= 2; ++i) {
                const QRect g = analyze->actionGeometry(
                    analyze->actions().at(i));
                check(colored_ink(menu_img,
                                  QRect(g.left() + 2, g.center().y() - 9,
                                        34, 18)),
                      "checkable submenu item renders colored icon");
            }
            analyze->hide();
        }
    }

    // ---- 串口快照纯逻辑 ----
    using namespace serial_watch;
    const SerialSnapshot norm = normalized(
        {port("COM3", "USB Serial"), port("COM1"), port("COM3"), port("")});
    check(norm.size() == 2 && norm[0].name == QStringLiteral("COM1")
              && norm[1].description == QStringLiteral("USB Serial"),
          "normalized sorts, dedupes, drops empty names");
    check(same_ports({port("COM3", "A")}, {port("COM3", "B")}),
          "same_ports ignores description change");
    check(!same_ports({port("COM3")}, {port("COM3"), port("COM4")}),
          "same_ports detects added port");

    SerialSnapshot added, removed;
    diff({port("COM1", "Built-in"), port("COM3", "USB Serial")},
         {port("COM1", "Built-in"), port("COM4", "CH340")},
         &added, &removed);
    check(added.size() == 1 && added[0].name == QStringLiteral("COM4")
              && added[0].description == QStringLiteral("CH340"),
          "diff added carries new description");
    check(removed.size() == 1 && removed[0].name == QStringLiteral("COM3")
              && removed[0].description == QStringLiteral("USB Serial"),
          "diff removed carries old description");

    // ---- 防抖状态机(假快照) ----
    SerialDebouncer deb;
    check(!deb.feed({port("COM1")}).confirmed, "baseline snapshot not reported");
    check(!deb.feed({port("COM1"), port("COM3", "USB Serial")}).confirmed,
          "single differing snapshot not reported");
    const auto r1 = deb.feed({port("COM1"), port("COM3", "USB Serial")});
    check(r1.confirmed && r1.added.size() == 1
              && r1.added[0].name == QStringLiteral("COM3") && r1.removed.isEmpty(),
          "two consistent snapshots confirm plug-in");
    check(!deb.feed({port("COM1")}).confirmed,
          "single removal snapshot not reported");
    check(!deb.feed({port("COM1"), port("COM3", "USB Serial")}).confirmed,
          "flap back to confirmed set clears pending");
    check(!deb.feed({port("COM1")}).confirmed,
          "removal after flap needs two consistent snapshots (1st)");
    const auto r2 = deb.feed({port("COM1")});
    check(r2.confirmed && r2.removed.size() == 1
              && r2.removed[0].description == QStringLiteral("USB Serial"),
          "two consistent snapshots confirm unplug with old description");
    check(!deb.feed({port("COM1", "Renamed")}).confirmed,
          "description-only change not reported");
    check(!deb.feed({port("COM5", "FTDI")}).confirmed,
          "swap needs two consistent snapshots (1st)");
    const auto r3 = deb.feed({port("COM5", "FTDI")});
    check(r3.confirmed && r3.added.size() == 1 && r3.removed.size() == 1
              && r3.added[0].name == QStringLiteral("COM5")
              && r3.removed[0].name == QStringLiteral("COM1"),
          "simultaneous add and remove confirmed together");
    deb.reset({port("COM9")});
    check(!deb.feed({port("COM9")}).confirmed, "reset baseline not reported");

    // ---- 分割间隙:样式 margin 沿轴分量叠加把手分配尺寸,把手宽 2px
    //      加两侧 margin 3px,块间总间隙须 8px(曾误写 10px margin +
    //      把手 8px,实际间隙 28px,字节视图左侧间隔过宽) ----
    for (const char* name : {"dark", "light"}) {
        theme::apply(QString::fromLatin1(name));
        for (const Qt::Orientation ori : {Qt::Horizontal, Qt::Vertical}) {
            QSplitter sp(ori);
            sp.setHandleWidth(2);
            for (int i = 0; i < 2; ++i) {
                auto* card = new QFrame(&sp);
                card->setProperty("cardPane", true);
                sp.addWidget(card);
            }
            sp.resize(800, 400);
            sp.show();
            app.processEvents();
            const int gap = ori == Qt::Horizontal
                ? sp.widget(1)->x() - (sp.widget(0)->x() + sp.widget(0)->width())
                : sp.widget(1)->y() - (sp.widget(0)->y() + sp.widget(0)->height());
            const int hot = ori == Qt::Horizontal ? sp.handle(1)->width()
                                                  : sp.handle(1)->height();
            std::printf("splitter %s %s gap=%d hot=%d\n", name,
                        ori == Qt::Horizontal ? "h" : "v", gap, hot);
            check(gap == 8 && hot >= 8, "splitter card gap is 8px, handle hot zone usable");
        }
    }

    // ---- 表头倒角:四角同心圆 5px。圆角写段上时段间拼接弧与
    //      外框间隙异常;改圆表头本体四角,段透明。像素断言:四角
    //      非面色(弧让开),弧内侧与左沿中段为面色,表格字段树同 ----
    for (const char* name : {"dark", "light"}) {
        theme::apply(QString::fromLatin1(name));
        QTableWidget table(30, 4);
        table.setHorizontalHeaderLabels({"#", "Time", "Delta", "Type"});
        table.verticalHeader()->setVisible(false);
        table.horizontalHeader()->setStretchLastSection(true);
        table.resize(700, 300);
        table.show();
        app.processEvents();
        const QImage img = table.grab().toImage();
        QHeaderView* hh = table.horizontalHeader();
        const QRect hr = hh->geometry();
        const QRgb face = img.pixel(hr.center().x(), hr.center().y());
        auto is_face = [&](int x, int y) {
            const QRgb px = img.pixel(x, y);
            return qAbs(qRed(px) - qRed(face)) < 12
                && qAbs(qGreen(px) - qGreen(face)) < 12
                && qAbs(qBlue(px) - qBlue(face)) < 12;
        };
        std::printf("header corner %s rect=%d,%d %dx%d\n", name,
                    hr.x(), hr.y(), hr.width(), hr.height());
        check(!is_face(hr.left(), hr.top()),
              "header top-left corner rounded clear of border");
        check(!is_face(hr.right(), hr.top()),
              "header top-right corner rounded before scrollbar");
        check(!is_face(hr.left(), hr.bottom())
                  && is_face(hr.left() + 2, hr.bottom() - 2),
              "header bottom-left corner rounded arc inside face");
        check(!is_face(hr.right(), hr.bottom())
                  && is_face(hr.right() - 2, hr.bottom() - 2),
              "header bottom-right corner rounded arc inside face");
        // 序号列首段无左边线直贯圆弧,段间分隔线保留,信息列
        // 末段右沿面色完整落在垂直滚动条左侧
        check(is_face(hr.left() + 1, hr.center().y()),
              "index section left edge has no straight border line");
        check(!is_face(hr.left() + hh->sectionSize(0), hr.center().y()),
              "header section separator line kept");
        check(is_face(hr.right() - 1, hr.center().y()),
              "info section right edge face before scrollbar");
        QTreeWidget tree;
        tree.setHeaderLabels({"Field", "Value"});
        tree.header()->setStretchLastSection(true);
        tree.addTopLevelItem(new QTreeWidgetItem({"Field0", "x"}));
        tree.resize(700, 300);
        tree.show();
        app.processEvents();
        const QImage timg = tree.grab().toImage();
        const QRect tr = tree.header()->geometry();
        const QRgb tface = timg.pixel(tr.center().x(), tr.center().y());
        auto tis_face = [&](int x, int y) {
            const QRgb px = timg.pixel(x, y);
            return qAbs(qRed(px) - qRed(tface)) < 12
                && qAbs(qGreen(px) - qGreen(tface)) < 12
                && qAbs(qBlue(px) - qBlue(tface)) < 12;
        };
        check(!tis_face(tr.left(), tr.top()),
              "tree header top-left arc clear of border");
        check(tis_face(tr.left() + 2, tr.top() + 2),
              "tree header left edge face at middle");
        check(!tis_face(tr.left(), tr.bottom())
                  && tis_face(tr.left() + 2, tr.bottom() - 2),
              "tree header bottom-left corner rounded arc inside face");
        check(!tis_face(tr.right(), tr.bottom())
                  && tis_face(tr.right() - 2, tr.bottom() - 2),
              "tree header bottom-right corner rounded arc inside face");
        // 停靠标题栏(信道示波器)下沿两角同圆:角点非描边色,
        // 弧内侧下沿描边在
        QMainWindow mw;
        auto* dock = new QDockWidget(QStringLiteral("Channel Scope"), &mw);
        auto* body = new QLabel(QStringLiteral("wave"), dock);
        body->setMinimumHeight(60);
        dock->setWidget(body);
        mw.addDockWidget(Qt::TopDockWidgetArea, dock);
        mw.setCentralWidget(new QWidget(&mw));
        mw.resize(700, 300);
        mw.show();
        app.processEvents();
        const QImage dimg = mw.grab().toImage();
        const QRect dr = dock->geometry();
        const int title_bottom = body->geometry().top() - 1;
        const QRgb edge = dimg.pixel(dr.center().x(), title_bottom);
        auto is_edge = [&](int x, int y) {
            const QRgb px = dimg.pixel(x, y);
            return qAbs(qRed(px) - qRed(edge)) < 12
                && qAbs(qGreen(px) - qGreen(edge)) < 12
                && qAbs(qBlue(px) - qBlue(edge)) < 12;
        };
        check(!is_edge(dr.left(), title_bottom)
                  && is_edge(dr.left() + 10, title_bottom),
              "dock title bottom-left corner rounded");
        check(!is_edge(dr.right(), title_bottom)
                  && is_edge(dr.right() - 10, title_bottom),
              "dock title bottom-right corner rounded");
        // 定宽列总宽小于视口(拓扑映射表邻居列定宽):表头条在末列
        // 收尾,空区不填面色,末段右两角弧完整不顶滚动条/外框
        QTableWidget fixed(30, 4);
        fixed.setHorizontalHeaderLabels({"TEI", "MAC", "Link", "Neighbors"});
        fixed.verticalHeader()->setVisible(false);
        for (int c = 0; c < 4; ++c)
            fixed.horizontalHeader()->resizeSection(c, 70);
        fixed.resize(700, 300);
        fixed.show();
        app.processEvents();
        const QImage fimg = fixed.grab().toImage();
        QHeaderView* fh = fixed.horizontalHeader();
        const QRect fr = fh->geometry();
        const int last_right = fr.left() + fh->length() - 1;
        const QRgb fface = fimg.pixel(fr.left() + 8, fr.center().y());
        auto fis_face = [&](int x, int y) {
            const QRgb px = fimg.pixel(x, y);
            return qAbs(qRed(px) - qRed(fface)) < 12
                && qAbs(qGreen(px) - qGreen(fface)) < 12
                && qAbs(qBlue(px) - qBlue(fface)) < 12;
        };
        std::printf("fixed header %s rect=%d,%d %dx%d length=%d\n", name,
                    fr.x(), fr.y(), fr.width(), fr.height(), fh->length());
        check(fh->length() < fr.width() - 100
                  && !fis_face(last_right + 30, fr.center().y()),
              "fixed header empty area beyond last section not filled");
        check(!fis_face(last_right, fr.top())
                  && fis_face(last_right - 2, fr.top() + 2)
                  && !fis_face(last_right, fr.bottom())
                  && fis_face(last_right - 2, fr.bottom() - 2),
              "fixed header last section right arcs rounded");
        check(!fis_face(fr.left(), fr.top())
                  && fis_face(fr.left() + 2, fr.top() + 2)
                  && !fis_face(fr.left(), fr.bottom())
                  && fis_face(fr.left() + 2, fr.bottom() - 2),
              "fixed header first section left arcs rounded");
        // 垂直表头可见(市场环境变量表):首段上两角、末段下两角同圆
        QTableWidget vert(3, 3);
        vert.setHorizontalHeaderLabels({"Name", "Value", "Desc"});
        vert.horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
        vert.resize(700, 300);
        vert.show();
        app.processEvents();
        const QImage vimg = vert.grab().toImage();
        const QRect vr = vert.verticalHeader()->geometry();
        const QRgb vface = vimg.pixel(vr.right() - 2, vr.top() + 12);
        auto vis_face = [&](int x, int y) {
            const QRgb px = vimg.pixel(x, y);
            return qAbs(qRed(px) - qRed(vface)) < 12
                && qAbs(qGreen(px) - qGreen(vface)) < 12
                && qAbs(qBlue(px) - qBlue(vface)) < 12;
        };
        check(!vis_face(vr.left(), vr.top())
                  && vis_face(vr.left() + 2, vr.top() + 2),
              "vertical header first section top arc rounded");
        const int vlast_bottom = vr.top() + vert.verticalHeader()->length() - 1;
        check(!vis_face(vr.left(), vlast_bottom)
                  && vis_face(vr.left() + 2, vlast_bottom - 2)
                  && !vis_face(vr.left() + 3, vlast_bottom + 10),
              "vertical header last section bottom arc rounded");
    }

    // ---- 捕获按钮/下拉框/主按钮圆角:四角弧让开不裁,弧内面色,
    //      下拉长选项文字区不钻箭头底(宽度够容纳文本加箭头位) ----
    for (const char* name : {"dark", "light"}) {
        theme::apply(QString::fromLatin1(name));
        QWidget w;
        auto* lay = new QVBoxLayout(&w);
        auto* btn = new QPushButton(QStringLiteral("Install"), &w);
        btn->setProperty("primaryButton", true);
        btn->setIcon(toolbar_icons::icon(ToolbarIcon::Install));
        btn->setIconSize(QSize(18, 18));
        auto* combo = new QComboBox(&w);
        combo->addItems({QStringLiteral("COM3 - USB Serial Port"),
                         QStringLiteral("COM10")});
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        lay->addWidget(btn);
        lay->addWidget(combo);
        w.resize(420, 140);
        w.show();
        app.processEvents();
        const QImage img = w.grab().toImage();
        const QRect br = btn->geometry();
        const QRgb bface = img.pixel(br.left() + 4, br.center().y());
        auto near = [](QRgb a, QRgb b) {
            return qAbs(qRed(a) - qRed(b)) < 16
                && qAbs(qGreen(a) - qGreen(b)) < 16
                && qAbs(qBlue(a) - qBlue(b)) < 16;
        };
        check(!near(img.pixel(br.left(), br.top()), bface)
                  && near(img.pixel(br.left() + 3, br.top() + 3), bface),
              "primary button top-left arc rounded not clipped");
        check(!near(img.pixel(br.right(), br.bottom()), bface)
                  && near(img.pixel(br.right() - 3, br.bottom() - 3), bface),
              "primary button bottom-right arc rounded not clipped");
        const QRect cr = combo->geometry();
        const QRgb cface = img.pixel(cr.left() + 4, cr.center().y());
                check(img.pixel(cr.left(), cr.top()) != cface
                  && near(img.pixel(cr.left() + 3, cr.top() + 3), cface),
              "combo top-left arc rounded not clipped");
        check(img.pixel(cr.right(), cr.bottom()) != cface,
              "combo bottom-right arc rounded before drop-down");
        check(combo->width() > combo->fontMetrics().horizontalAdvance(
                  QStringLiteral("COM3 - USB Serial Port")) + 28,
              "combo width leaves drop-down arrow room for text");
        check(!btn->icon().isNull() && btn->iconSize() == QSize(18, 18),
              "replicated primary button carries color icon");
    }


    // ---- 菜单下拉:项底透明不叠圆角块,悬停柔和选中色非实心蓝,
    //      勾选列与快捷键位在,菜单栏选中同柔和色 ----
    for (const char* name : {"dark", "light"}) {
        theme::apply(QString::fromLatin1(name));
        QMenu menu;
        auto* a1 = menu.addAction(QStringLiteral("Apply Display Filter"));
        a1->setShortcut(QKeySequence(QStringLiteral("Ctrl+F")));
        auto* a2 = menu.addAction(QStringLiteral("Channel Timeline"));
        a2->setCheckable(true);
        a2->setChecked(true);
        auto* a3 = menu.addAction(QStringLiteral("Scope Detached"));
        a3->setCheckable(true);
        menu.addSeparator();
        auto* sub = menu.addMenu(QStringLiteral("More"));
        sub->addAction(QStringLiteral("Sub Item"));
        auto* a4 = menu.addAction(QStringLiteral("Disabled Item"));
        a4->setEnabled(false);
        menu.popup(QPoint(60, 60));
        app.processEvents();
        menu.setActiveAction(a2);
        app.processEvents();
        const QImage mimg = menu.grab().toImage();
        auto near2 = [](QRgb a, QRgb b) {
            return qAbs(qRed(a) - qRed(b)) < 16
                && qAbs(qGreen(a) - qGreen(b)) < 16
                && qAbs(qBlue(a) - qBlue(b)) < 16;
        };
        const QRgb menu_bg = mimg.pixel(menu.actionGeometry(a1).right() - 2,
                                        menu.actionGeometry(a1).center().y());
        const QRect g1 = menu.actionGeometry(a1);
        const QRect g2 = menu.actionGeometry(a2);
        const QRect g3 = menu.actionGeometry(a3);
        std::printf("menu %s size=%dx%d g1=%d,%d %dx%d g2y=%d\n", name,
                    menu.width(), menu.height(), g1.x(), g1.y(),
                    g1.width(), g1.height(), g2.y());
        // 未选中项左内侧为菜单底色(透明项底),不是异色圆角块
        check(near2(mimg.pixel(g1.left() + 2, g1.center().y()), menu_bg)
                  && near2(mimg.pixel(g3.left() + 2, g3.center().y()), menu_bg),
              "menu items transparent, no stacked rounded blocks");
        // 选中项上色但不是上游实心强调蓝 #1A72BB
        const QRgb sel = mimg.pixel(g2.left() + 2, g2.center().y());
        check(!near2(sel, menu_bg) && !near2(sel, qRgb(0x1A, 0x72, 0xBB)),
              "menu selected item soft highlight not solid blue");
        // 勾选列:已勾选项左列有指示器像素(非底非选中色),未勾选亦有框
        auto column_has_mark = [&](const QRect& g, QRgb bg) {
            for (int y = g.top() + 3; y < g.bottom() - 2; ++y)
                for (int x = g.left() + 6; x < g.left() + 30; ++x)
                    if (!near2(mimg.pixel(x, y), bg)) return true;
            return false;
        };
        check(column_has_mark(g2, sel) && column_has_mark(g3, menu_bg),
              "menu check indicator column drawn checked and unchecked");
        // 快捷键位:首项右区有快捷键文字像素,且各行等宽右对齐
        bool shortcut_ink = false;
        for (int y = g1.top() + 3; y < g1.bottom() - 2 && !shortcut_ink; ++y)
            for (int x = g1.right() - 70; x < g1.right() - 24; ++x)
                if (!near2(mimg.pixel(x, y), menu_bg)) shortcut_ink = true;
        check(shortcut_ink && g1.width() == g2.width()
                  && g2.width() == g3.width(),
              "menu shortcut drawn right aligned, rows equal width");
        // 分隔线画出且不贴边
        const QRect gsep = menu.actionGeometry(menu.actions().at(3));
        check(!near2(mimg.pixel(gsep.center().x(), gsep.center().y()), menu_bg)
                  && near2(mimg.pixel(gsep.left() + 2, gsep.center().y()), menu_bg),
              "menu separator drawn inset from edges");
        menu.hide();
    }

    // ---- 全部下拉面扫尾:组合弹层选中字色/数值框按钮/
    //      带菜单按钮指示器/子菜单右箭头/日期框下拉钮,深浅同口径 ----
    for (const char* name : {"dark", "light"}) {
        const bool dark = QLatin1String(name) == QLatin1String("dark");
        theme::apply(QString::fromLatin1(name));
        auto near3 = [](QRgb a, QRgb b) {
            return qAbs(qRed(a) - qRed(b)) < 20
                && qAbs(qGreen(a) - qGreen(b)) < 20
                && qAbs(qBlue(a) - qBlue(b)) < 20;
        };
        auto ink_in = [&](const QImage& im, const QRect& r, QRgb bg) {
            for (int y = r.top(); y <= r.bottom() && y < im.height(); ++y)
                for (int x = r.left(); x <= r.right() && x < im.width(); ++x)
                    if (x >= 0 && y >= 0 && !near3(im.pixel(x, y), bg))
                        return true;
            return false;
        };
        QWidget w;
        // 窗口底色纯红:数值框右上角弧让开处露出窗口底色,
        // 与面色只差一点时容差判断永远过不了,对比底色才判得准
        QPalette wpal = w.palette();
        wpal.setColor(QPalette::Window, Qt::red);
        w.setPalette(wpal);
        // 深色主题样式表盖过调色板,红底须再以样式表钉住才生效
        w.setObjectName(QStringLiteral("spinCornerProbe"));
        w.setStyleSheet(QStringLiteral(
            "#spinCornerProbe { background-color: #ff0000; }"));
        w.setAutoFillBackground(true);
        auto* lay = new QVBoxLayout(&w);
        auto* combo = new QComboBox(&w);
        combo->addItems({QStringLiteral("COM3 - USB Serial Port"),
                         QStringLiteral("COM10 - CH340"),
                         QStringLiteral("COM1")});
        combo->setCurrentIndex(1);
        auto* spin = new QSpinBox(&w);
        spin->setRange(0, 100);
        spin->setValue(42);
        auto* tbtn = new QToolButton(&w);
        tbtn->setText(QStringLiteral("More"));
        auto* tmenu = new QMenu(tbtn);
        tmenu->addAction(QStringLiteral("Item"));
        tbtn->setMenu(tmenu);
        tbtn->setPopupMode(QToolButton::MenuButtonPopup);
        auto* pbtn = new QPushButton(QStringLiteral("Actions"), &w);
        auto* pmenu = new QMenu(pbtn);
        pmenu->addAction(QStringLiteral("Item"));
        pbtn->setMenu(pmenu);
        auto* dt = new QDateTimeEdit(QDateTime::currentDateTime(), &w);
        lay->addWidget(combo);
        lay->addWidget(spin);
        lay->addWidget(tbtn);
        lay->addWidget(pbtn);
        lay->addWidget(dt);
        w.resize(460, 300);
        w.show();
        app.processEvents();
        // 组合弹层:选中行柔和底且文字墨色与底反差足够
        // (浅色曾白字浅蓝底),弹层四角圆
        combo->showPopup();
        app.processEvents();
        QWidget* popup = combo->view()->window();
        const QImage pimg = popup->grab().toImage();
        const QRect sel = combo->view()->visualRect(
            combo->model()->index(1, 0));
        const QPoint sel_tl = combo->view()->viewport()->mapTo(
            popup, sel.topLeft());
        const QRgb sel_bg = pimg.pixel(sel_tl.x() + 2, sel_tl.y() + sel.height() / 2);
        const QRgb want_bg = dark ? qRgb(0x34, 0x67, 0x92)
                                  : qRgb(0xD9, 0xE9, 0xF8);
        bool text_ink = false;
        for (int y = sel_tl.y() + 2; y < sel_tl.y() + sel.height() - 2; ++y)
            for (int x = sel_tl.x() + 4; x < qMin(sel_tl.x() + sel.width() - 4, pimg.width() - 1); ++x) {
                const QRgb px = pimg.pixel(x, y);
                const int lum = (qRed(px) * 3 + qGreen(px) * 6 + qBlue(px)) / 10;
                if (dark ? lum > 170 : lum < 110) text_ink = true;
            }
        std::printf("combo popup %s size=%dx%d selbg=%02x%02x%02x\n", name,
                    popup->width(), popup->height(),
                    qRed(sel_bg), qGreen(sel_bg), qBlue(sel_bg));
        check(near3(sel_bg, want_bg) && text_ink,
              "combo popup selected row soft bg with readable text ink");
        check(!near3(pimg.pixel(0, 0), sel_bg)
                  && pimg.pixel(0, 0) != pimg.pixel(pimg.width() / 2, 2),
              "combo popup top corner rounded clear");
        combo->hidePopup();
        // 数值框:右列上下箭头都有墨,右上角弧让开
        const QImage wimg = w.grab().toImage();
        const QRect sr = spin->geometry();
        const QRgb sface = wimg.pixel(sr.left() + 4, sr.center().y());
        check(ink_in(wimg, QRect(sr.right() - 16, sr.top() + 2, 14,
                                 sr.height() / 2 - 3), sface)
                  && ink_in(wimg, QRect(sr.right() - 16, sr.center().y() + 2,
                                        14, sr.height() / 2 - 3), sface)
                  && !near3(wimg.pixel(sr.right(), sr.top()), sface),
              "spinbox up/down arrows drawn inside rounded corner");
        // 带菜单按钮:工具按钮菜单钮与普通按钮指示器都有下拉箭头墨
        const QRect tr = tbtn->geometry();
        const QRect pr = pbtn->geometry();
        const QRgb bface2 = wimg.pixel(tr.left() + 3, tr.center().y());
        check(ink_in(wimg, QRect(tr.right() - 15, tr.top() + 3, 13,
                                 tr.height() - 6), bface2)
                  && ink_in(wimg, QRect(pr.right() - 20, pr.top() + 3, 17,
                                        pr.height() - 6),
                            wimg.pixel(pr.left() + 3, pr.center().y())),
              "tool/push button menu indicator arrow drawn");
        // 子菜单右箭头 + 日期框下拉箭头
        QMenu menu2;
        auto* sub2 = menu2.addMenu(QStringLiteral("Submenu"));
        sub2->addAction(QStringLiteral("Leaf"));
        menu2.popup(QPoint(60, 60));
        app.processEvents();
        const QImage m2 = menu2.grab().toImage();
        const QRect sg = menu2.actionGeometry(menu2.actions().at(0));
        const QRgb mbg = m2.pixel(sg.left() + 2, sg.center().y());
        const QRect dr2 = dt->geometry();
        check(ink_in(m2, QRect(sg.right() - 22, sg.top() + 3, 18,
                               sg.height() - 6), mbg)
                  && ink_in(wimg, QRect(dr2.right() - 20, dr2.top() + 3, 17,
                                        dr2.height() - 6),
                            wimg.pixel(dr2.left() + 4, dr2.center().y())),
              "submenu right arrow and datetime up-down arrows drawn");
        menu2.hide();
    }

    // ---- 插件面板渲染(复刻样本,非真实接线):自建五类页签/统计条/
    //      报表主按钮,只证深浅主题下页签栏与按钮有彩色像素、窄宽
    //      多标签滚动按钮出现;真实面板接线见源码断言 ----
    for (int theme_i = 0; theme_i < 2; ++theme_i) {
        theme::apply(QString::fromLatin1(theme_i == 0 ? "dark" : "light"));
        QWidget host;
        auto* lay = new QVBoxLayout(&host);
        auto* tabs = new QTabWidget(&host);
        tabs->setIconSize(QSize(18, 18));
        const ToolbarIcon tab_icons[] = {ToolbarIcon::Topology,
            ToolbarIcon::Refresh, ToolbarIcon::AnalyzeMenu,
            ToolbarIcon::Export, ToolbarIcon::PluginMenu};
        const char* names[] = {"Topo", "Replay", "Diag", "Report", "Stats"};
        for (int i = 0; i < 5; ++i)
            tabs->addTab(new QWidget(tabs),
                         toolbar_icons::icon(tab_icons[i]),
                         QString::fromLatin1(names[i]));
        lay->addWidget(tabs);
        auto* row = new QHBoxLayout();
        auto* stats_icon = new QLabel(&host);
        stats_icon->setPixmap(toolbar_icons::render(ToolbarIcon::PluginPanel, 18));
        row->addWidget(stats_icon);
        auto* stats = new QLabel(QStringLiteral("Accept: 3  Reject: 1"), &host);
        stats->setProperty("panelTitle", true);
        row->addWidget(stats, 1);
        lay->addLayout(row);
        auto* btn = new QPushButton(QStringLiteral("Generate report"), &host);
        btn->setIcon(toolbar_icons::icon(ToolbarIcon::Export));
        btn->setIconSize(QSize(18, 18));
        btn->setProperty("primaryButton", true);
        lay->addWidget(btn);
        host.resize(520, 260);
        host.show();
        app.processEvents();
        const QImage img = host.grab().toImage();
        auto colorful = [&img](const QRect& r) {
            int n = 0;
            for (int y = r.top(); y <= r.bottom() && y < img.height(); ++y)
                for (int x = r.left(); x <= r.right() && x < img.width(); ++x) {
                    const QRgb px = img.pixel(x, y);
                    const int mx = qMax(qRed(px), qMax(qGreen(px), qBlue(px)));
                    const int mn = qMin(qRed(px), qMin(qGreen(px), qBlue(px)));
                    if (mx - mn > 60) ++n;
                }
            return n;
        };
        const QRect tab_bar = tabs->tabBar()->geometry().translated(
            tabs->geometry().topLeft());
        check(colorful(tab_bar) > 40,
              "plugin panel tab icons colorful");
        check(colorful(stats_icon->geometry()) > 10,
              "plugin panel stats icon colorful");
        check(colorful(btn->geometry()) > 40,
              "plugin panel report button icon colorful");
        // 属性标签禁用态须保留底色:QLabel:disabled 与属性选择器特异性
        // 同档(0,1,1),靠后写者胜,不在禁用态重申则置灰丢底色
        const QRect chip(stats->mapTo(&host, QPoint(0, 0)), stats->size());
        const QColor chip_on = img.pixelColor(chip.right() - 5,
                                              chip.center().y());
        const QColor panel_bg = img.pixelColor(2, chip.center().y());
        stats->setEnabled(false);
        app.processEvents();
        const QColor chip_off = host.grab().toImage().pixelColor(
            chip.right() - 5, chip.center().y());
        stats->setEnabled(true);
        app.processEvents();
        check(chip_on == chip_off && (theme_i != 0 || chip_on != panel_bg),
              "panel title chip keeps fill when disabled");
        host.hide();

        // 标签变多放不下:窄宽多标签不挤压,左右滚动按钮出现
        QWidget narrow;
        auto* nlay = new QVBoxLayout(&narrow);
        auto* ntabs = new QTabWidget(&narrow);
        ntabs->setIconSize(QSize(18, 18));
        ntabs->setMovable(true);
        ntabs->setElideMode(Qt::ElideNone);
        ntabs->setUsesScrollButtons(true);
        for (int i = 0; i < 12; ++i)
            ntabs->addTab(new QWidget(ntabs),
                          toolbar_icons::icon(tab_icons[i % 5]),
                          QStringLiteral("Plugin tab %1").arg(i + 1));
        nlay->addWidget(ntabs);
        narrow.resize(360, 180);
        narrow.show();
        app.processEvents();
        int scroll_btns = 0;
        for (auto* b : ntabs->tabBar()->findChildren<QToolButton*>())
            if (b->isVisible()) ++scroll_btns;
        check(ntabs->usesScrollButtons() && scroll_btns >= 2,
              "plugin tabs overflow scroll buttons visible");
        check(ntabs->tabBar()->tabRect(0).width() > 70,
              "plugin tabs overflow not squeezed");
        check(ntabs->tabBar()->tabRect(11).right() > ntabs->width(),
              "plugin tabs overflow beyond width scrollable");
        const QString shot = QString::fromLocal8Bit(
            qgetenv("PLUGIN_TABS_SHOT"));
        if (!shot.isEmpty())
            narrow.grab().save(shot + (theme_i == 0 ? "-dark.png"
                                                    : "-light.png"));
        narrow.hide();
    }

    // ---- 主按钮状态对比:悬停/按下底色须留在强调色深浅档,白字
    //      对比 >=4.5(曾借普通按钮浅底,浅色悬停白字浅底文字消失);
    //      禁用透明底且文字墨与底可分辨 ----
    {
        auto luminance = [](QRgb px) {
            auto lin = [](int v) {
                const double c = v / 255.0;
                return c <= 0.03928 ? c / 12.92
                                    : std::pow((c + 0.055) / 1.055, 2.4);
            };
            return 0.2126 * lin(qRed(px)) + 0.7152 * lin(qGreen(px))
                + 0.0722 * lin(qBlue(px));
        };
        auto contrast = [&](QRgb a, QRgb b) {
            const double hi = qMax(luminance(a), luminance(b));
            const double lo = qMin(luminance(a), luminance(b));
            return (hi + 0.05) / (lo + 0.05);
        };
        for (const char* name : {"dark", "light"}) {
            theme::apply(QString::fromLatin1(name));
            QWidget w;
            auto* lay = new QVBoxLayout(&w);
            auto* btn = new QPushButton(QStringLiteral("Install"), &w);
            btn->setProperty("primaryButton", true);
            lay->addWidget(btn);
            w.resize(320, 90);
            w.show();
            app.processEvents();
            const QRect br = btn->geometry();
            auto face = [&]() {
                const QImage img = w.grab().toImage();
                return img.pixel(br.left() + 3, br.center().y());
            };
            const QRgb normal = face();
            // 悬停态走真实鼠标事件(offscreen 无指针,WA_UnderMouse
            // 直写会被事件循环清掉):进入加移动置 underMouse
            btn->setMouseTracking(true);
            const QPoint local = btn->rect().center();
            // 花括号初始化:圆括号首参 QPointF(local) 会被解析成参数声明
            QEnterEvent enter{QPointF(local), QPointF(local),
                              QPointF(btn->mapToGlobal(local))};
            QApplication::sendEvent(btn, &enter);
            QMouseEvent move(QEvent::MouseMove, QPointF(local),
                             QPointF(btn->mapToGlobal(local)),
                             Qt::NoButton, Qt::NoButton,
                             Qt::NoModifier);
            QApplication::sendEvent(btn, &move);
            btn->update();
            app.processEvents();
            const QRgb hover = face();
            std::printf("primary %s hover=%02x%02x%02x contrast=%.2f\n",
                        name, qRed(hover), qGreen(hover), qBlue(hover),
                        contrast(hover, qRgb(0xFF, 0xFF, 0xFF)));
            check(hover != normal
                      && contrast(hover, qRgb(0xFF, 0xFF, 0xFF)) >= 4.5,
                  "primary button hover keeps white text readable");
            btn->setDown(true);
            app.processEvents();
            const QRgb pressed = face();
            std::printf("primary %s pressed=%02x%02x%02x contrast=%.2f\n",
                        name, qRed(pressed), qGreen(pressed),
                        qBlue(pressed),
                        contrast(pressed, qRgb(0xFF, 0xFF, 0xFF)));
            check(pressed != hover
                      && contrast(pressed, qRgb(0xFF, 0xFF, 0xFF)) >= 4.5,
                  "primary button pressed keeps white text readable");
            btn->setDown(false);
            QEvent leave(QEvent::Leave);
            QApplication::sendEvent(btn, &leave);
            btn->setEnabled(false);
            app.processEvents();
            const QImage img = w.grab().toImage();
            const QRgb bg = img.pixel(2, 2);
            double ink = 0.0;
            for (int y = br.top() + 3; y < br.bottom() - 2; ++y)
                for (int x = br.left() + 3; x < br.right() - 2; ++x)
                    ink = qMax(ink, contrast(img.pixel(x, y), bg));
            std::printf("primary %s disabled ink contrast=%.2f\n",
                        name, ink);
            check(ink >= 2.0,
                  "primary button disabled text distinguishable from bg");
        }
    }

    // ---- 真实接线(实例化):MCP 与报文封装菜单链真实启动器源码,
    //      菜单与动作由真实代码创建并挂图标,漏挂即红 ----
    {
        theme::apply(QStringLiteral("dark"));
        QMainWindow mw;
        McpLauncher launcher(&mw);
        QMenu* mcp_menu = launcher.setup_menu(mw.menuBar(), &mw);
        auto icon_ok = [](const QIcon& icon) {
            int opaque = 0, colors = 0;
            qint64 alpha_sum = 0;
            image_stats(icon.pixmap(QSize(32, 32)).toImage(),
                        &opaque, &colors, &alpha_sum);
            return !icon.isNull() && opaque > 32 * 32 / 20 && colors >= 2;
        };
        check(mcp_menu != nullptr && icon_ok(mcp_menu->menuAction()->icon()),
              "real MCP menu exists with color icon");
        int mcp_actions = 0;
        for (QAction* act : mcp_menu->actions()) {
            if (act->isSeparator()) continue;
            ++mcp_actions;
            check(icon_ok(act->icon()),
                  "real MCP submenu action carries color icon");
        }
        check(mcp_actions == 4, "real MCP menu has four actions");
        QMenu* tools_menu = mw.menuBar()->addMenu(QStringLiteral("Tools"));
        frame_wrap::add_to_menu(tools_menu, &mw);
        check(tools_menu->actions().size() == 1
                  && icon_ok(tools_menu->actions().first()->icon()),
              "real frame wrap action exists with color icon");
    }

    // ---- 真实接线(源码断言):主窗口/市场/插件面板不实例化(依赖
    //      整套应用与插件引擎),读真实源码断言图标与主按钮接线行
    //      存在;复刻样本自挂图标绿了不算数,真实处漏挂在此变红 ----
    {
        auto read_source = [](const char* rel) {
            QFile f(QStringLiteral(BPLC_REPO_DIR "/")
                    + QString::fromLatin1(rel));
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
                return QString();
            return QString::fromUtf8(f.readAll());
        };
        auto wiring = [&](const QString& src, const char* rel,
                          const QList<const char*>& lines) {
            check(!src.isEmpty(), "real source readable for wiring assert");
            for (const char* line : lines) {
                const bool present =
                    src.contains(QString::fromLatin1(line));
                if (!present)
                    std::printf("missing wiring in %s: %s\n", rel, line);
                check(present, "real wiring line present");
            }
        };
        wiring(read_source("src/app/mainwindow.cpp"),
               "src/app/mainwindow.cpp",
               {"menu_capture->setIcon(toolbar_icons::icon(ToolbarIcon::CaptureMenu))",
                "menu_analyze->setIcon(toolbar_icons::icon(ToolbarIcon::AnalyzeMenu))",
                "menu_tools->setIcon(toolbar_icons::icon(ToolbarIcon::ToolsMenu))",
                "menu_help->setIcon(toolbar_icons::icon(ToolbarIcon::HelpMenu))",
                "menu_plugin->setIcon(toolbar_icons::icon(ToolbarIcon::PluginMenu))",
                "set_act_icon(act_start, ToolbarIcon::Start)",
                "set_act_icon(act_stop, ToolbarIcon::Stop)",
                "set_act_icon(act_pause, ToolbarIcon::Pause)",
                "set_act_icon(act_clear, ToolbarIcon::Clear)",
                "set_act_icon(act_export, ToolbarIcon::Export)",
                "set_act_icon(act_filt, ToolbarIcon::Apply)",
                "set_act_icon(m_act_timeline, ToolbarIcon::Timeline)",
                "set_act_icon(m_act_timeline_float, ToolbarIcon::ScopeDetached)",
                "set_act_icon(act_check, ToolbarIcon::Update)",
                "set_act_icon(act_about, ToolbarIcon::About)",
                "act_dir->setIcon(toolbar_icons::icon(ToolbarIcon::PluginDir))",
                "act_market->setIcon(toolbar_icons::icon(ToolbarIcon::PluginMarket))",
                "m_act_show_plugin->setIcon(toolbar_icons::icon(ToolbarIcon::PluginPanel))",
                "m_plugin_tabs->setUsesScrollButtons(true)",
                "m_plugin_tabs->setElideMode(Qt::ElideNone)",
                "m_plugin_tabs->addTab(panel, toolbar_icons::icon(tab_icon),",
                "ptype == QLatin1String(\"topo\")   ? ToolbarIcon::Topology",
                "ptype == QLatin1String(\"replay\") ? ToolbarIcon::Refresh",
                "ptype == QLatin1String(\"diag\")   ? ToolbarIcon::AnalyzeMenu",
                "ptype == QLatin1String(\"report\") ? ToolbarIcon::Export",
                "lab_filter->setForegroundRole(QPalette::WindowText)",
                "lab_goto->setForegroundRole(QPalette::WindowText)"});
        // 系统通知应用名与软件标题一致:exe FileDescription(Windows
        // 通知横幅取此)与 applicationDisplayName 均须为标题名
        wiring(read_source("BPLC_STA_Monitor.pro"),
               "BPLC_STA_Monitor.pro",
               {"QMAKE_TARGET_PRODUCT = \"BPLC STA Monitor\"",
                "QMAKE_TARGET_DESCRIPTION = \"BPLC STA Monitor\""});
        wiring(read_source("main.cpp"), "main.cpp",
               {"QStringLiteral(\"BPLC STA Monitor\")",
                "#include \"app_theme.h\""});
        wiring(read_source("src/app/mainwindow.cpp"),
               "src/app/mainwindow.cpp",
               {"setWindowTitle(QStringLiteral(\"BPLC STA Monitor v%1\")"});
        // 导出默认文件名用当前协议名作前缀:主窗口须把协议 id 传进导出服务
        wiring(read_source("src/app/mainwindow.cpp"),
               "src/app/mainwindow.cpp",
               {"m_export->export_model(this, m_model, appcfg::protocol())"});
        // 导出期间 pending 封顶:入队须过闸门,丢弃数进状态栏 Drop
        wiring(read_source("src/app/mainwindow.cpp"),
               "src/app/mainwindow.cpp",
               {"if (!m_pending_gate.admit(m_pending.size())) {",
                "m_tl_gap_pending = true;",
                "entry.tl_gap_before = m_tl_gap_pending;",
                "const qint64 dropped = v(Key::KEY_DROPPED) + m_pending_gate.dropped;",
                "m_pending_gate.reset();"});
        // 回放时间标签帧须进时间轴喂数器断段,不沿旧轴续排
        wiring(read_source("src/app/mainwindow.cpp"),
               "src/app/mainwindow.cpp",
               {"in.time_tag = e.meta.replay_time_tag;",
                "in.gap_before = e.tl_gap_before;"});
        wiring(read_source("docs/USER_MANUAL_zh-CN.md"),
               "docs/USER_MANUAL_zh-CN.md",
               {"# BPLC STA Monitor"});
        wiring(read_source("docs/USER_MANUAL_en.md"),
               "docs/USER_MANUAL_en.md",
               {"# BPLC STA Monitor"});
        // 安装器:显示名与文件系统名分离,快捷方式/开始菜单名不带斜杠
        // (斜杠会被当路径分隔符,产品名弄坏且卸载删不掉),历史斜杠名残留
        // 安装与卸载都清;显示名须与 .pro 产品名同源,免得两处各改一半
        {
            const QString nsi = read_source("scripts/installer.nsi");
            wiring(nsi, "scripts/installer.nsi",
                   {"!define PRODUCT_NAME \"BPLC STA Monitor\"",
                    "!define SHORTCUT_NAME \"BPLC STA Monitor\"",
                    "Name \"${PRODUCT_NAME} v${VERSION}\"",
                    "BrandingText \"${PRODUCT_NAME}\"",
                    "\"DisplayName\" \"${PRODUCT_NAME}\"",
                    "\"DisplayIcon\" \"$INSTDIR\\BPLC_STA_Monitor.exe\"",
                    "CreateDirectory \"$SMPROGRAMS\\${SHORTCUT_NAME}\"",
                    "CreateShortcut \"$SMPROGRAMS\\${SHORTCUT_NAME}\\${SHORTCUT_NAME}.lnk\"",
                    "CreateShortcut \"$SMPROGRAMS\\${SHORTCUT_NAME}\\Uninstall.lnk\"",
                    "CreateShortcut \"$DESKTOP\\${SHORTCUT_NAME}.lnk\"",
                    "Delete \"$DESKTOP\\${SHORTCUT_NAME}.lnk\"",
                    "RMDir /r \"$SMPROGRAMS\\${SHORTCUT_NAME}\"",
                    "Delete \"$DESKTOP\\HPLCRF STA Monitor.lnk\"",
                    "Delete \"$DESKTOP\\HPLC\\RF STA Monitor.lnk\"",
                    "Delete \"$SMPROGRAMS\\HPLCRF STA Monitor.lnk\"",
                    "RMDir /r \"$SMPROGRAMS\\HPLCRF STA Monitor\"",
                    "RMDir /r \"$SMPROGRAMS\\HPLC\\RF STA Monitor\""});
            QString product;
            QString shortcut;
            for (const QString& line : nsi.split(QLatin1Char('\n'))) {
                const QString t = line.trimmed();
                if (t.startsWith(QStringLiteral("!define PRODUCT_NAME")))
                    product = t.section(QLatin1Char('"'), 1, 1);
                else if (t.startsWith(QStringLiteral("!define SHORTCUT_NAME")))
                    shortcut = t.section(QLatin1Char('"'), 1, 1);
            }
            check(!product.isEmpty() && product == shortcut,
                  "installer display name equals shortcut fs name");
            check(!shortcut.contains(QLatin1Char('/'))
                      && !shortcut.contains(QLatin1Char('\\')),
                  "installer shortcut name has no path separator");
            check(read_source("BPLC_STA_Monitor.pro")
                      .contains(QStringLiteral("QMAKE_TARGET_PRODUCT = \"%1\"")
                                    .arg(product)),
                  "installer display name matches .pro product name");
            bool slash_in_fs_path = false;
            for (const QString& line : nsi.split(QLatin1Char('\n'))) {
                const QString t = line.trimmed();
                if ((t.startsWith(QStringLiteral("CreateShortcut"))
                     || t.startsWith(QStringLiteral("CreateDirectory"))
                     || t.startsWith(QStringLiteral("Delete"))
                     || t.startsWith(QStringLiteral("RMDir")))
                    && t.contains(QStringLiteral("${PRODUCT_NAME}")))
                    slash_in_fs_path = true;
            }
            check(!slash_in_fs_path,
                  "installer fs paths never use the display name directly");
        }
        wiring(read_source("src/plugin/market/market_dialog.cpp"),
               "src/plugin/market/market_dialog.cpp",
               {"btn_icon(m_btn_restart, ToolbarIcon::Reload)",
                "btn_icon(m_btn_install, ToolbarIcon::Install)",
                "m_btn_install->setProperty(\"primaryButton\", true)",
                "btn_icon(m_btn_uninstall, ToolbarIcon::Uninstall)",
                "m_tabs->addTab(m_readme, toolbar_icons::icon(ToolbarIcon::Readme)",
                "m_tabs->addTab(m_settings_scroll, toolbar_icons::icon(ToolbarIcon::Settings)",
                "m_tabs->addTab(m_env_table, toolbar_icons::icon(ToolbarIcon::EnvVar)",
                "btn_icon(btn_file, ToolbarIcon::InstallFile)",
                "btn_icon(btn_refresh, ToolbarIcon::Refresh)",
                "btn_icon(btn_close, ToolbarIcon::Close)",
                "btn_icon(btn, ToolbarIcon::Update)",
                "btn_icon(save, ToolbarIcon::Save)",
                "card->setGeometry(m_list->visualItemRect(it))",
                "connect(m_list->verticalScrollBar(), &QScrollBar::valueChanged",
                "m_list->installEventFilter(this)",
                "f.setPixelSize(f.pixelSize() + 6)"});
        wiring(read_source("src/app/app_theme.cpp"),
               "src/app/app_theme.cpp",
               {"self->styleHint(QStyle::SH_UnderlineShortcut, item, widget)",
                "checked_bg(!light)",
                "checked_bg(true).name()",
                "checked_bg(false).name()"});
        wiring(read_source("src/topo/topo_window.cpp"),
               "src/topo/topo_window.cpp",
               {"state->nodes.constFind(a)",
                "topo_anim::neighbor_order_less(",
                "m_nid_combo->addItem(toolbar_icons::icon(ToolbarIcon::Topology)",
                "m_nid_combo->setMinimumWidth(need)",
                "hudControlCard",
                "connect(m_hud_opacity_slider, &QSlider::sliderReleased",
                "if (!m_hud_opacity_slider->isSliderDown())",
                "toolbar_icons::render(ToolbarIcon::Settings, 16)"});
        wiring(read_source("src/plugin/app_integration/plugin_panels.cpp"),
               "src/plugin/app_integration/plugin_panels.cpp",
               {"stats_icon->setPixmap(toolbar_icons::render(ToolbarIcon::PluginPanel, 18))",
                "m_stats->setProperty(\"panelTitle\", true)",
                "m_btn->setIcon(toolbar_icons::icon(ToolbarIcon::Export))",
                "m_btn->setProperty(\"primaryButton\", true)"});
    }

    // ---- Qlementine 主题:两主题 apply 后应用样式本身即 QlementineStyle
    //      子类(不外包代理,否则其内部 qobject_cast 自判全失败),
    //      AutoIconColor::None 保彩色图标,
    //      全局 QSS 清空,调色板/字体随主题,主题值可持久化;
    //      通讯设置下拉五项(auto/dark/light/qlementine 深/浅)源码断言 ----
    {
        const struct { const char* value; bool dark; } qthemes[] = {
            {"qlementine-dark", true},
            {"qlementine-light", false},
        };
        for (const auto& qt : qthemes) {
            const QString v = QString::fromLatin1(qt.value);
            theme::apply(v);
            auto* qstyle =
                qobject_cast<oclero::qlementine::QlementineStyle*>(
                    app.style());
            check(qstyle != nullptr
                      && qobject_cast<QProxyStyle*>(app.style()) == nullptr,
                  "qlementine app style is QlementineStyle subclass, no proxy");
            check(qstyle != nullptr
                      && qstyle->autoIconColor()
                             == oclero::qlementine::AutoIconColor::None,
                  "qlementine auto icon color is None");
            check(app.styleSheet().isEmpty(),
                  "qlementine clears global stylesheet");
            check((app.palette().color(QPalette::Window).lightness() < 128)
                      == qt.dark,
                  "qlementine palette follows dark/light");
            check(app.font().family() == QStringLiteral("Inter"),
                  "qlementine app font is Inter");
            check(theme::is_dark(v) == qt.dark,
                  "theme is_dark matches qlementine variant");
            {
                // 下拉弹层宽不被代理层压窄(外包代理时 99px 缩到 55px)
                QComboBox combo;
                combo.addItems({QStringLiteral("COM10 - USB Serial Port"),
                                QStringLiteral("COM3")});
                combo.resize(220, 32);
                combo.show();
                app.processEvents();
                combo.showPopup();
                app.processEvents();
                const int popup_w = combo.view()->window()->width();
                std::printf("qlementine %s combo popup width=%d\n",
                            qt.value, popup_w);
                check(popup_w >= 150,
                      "qlementine combo popup width not squeezed by proxy");
                combo.hidePopup();
                // 菜单栏条目 && 是字面 &,量宽须含一个 & 的宽度
                QStyleOptionMenuItem item;
                item.text = QStringLiteral("A&&B");
                QPixmap pm(16, 16);
                pm.fill(Qt::red);
                item.icon = QIcon(pm);
                item.fontMetrics = QFontMetrics(app.font());
                const QSize sz = app.style()->sizeFromContents(
                    QStyle::CT_MenuBarItem, &item, QSize(), nullptr);
                const int icon_w = app.style()->pixelMetric(
                    QStyle::PM_SmallIconSize, &item, nullptr);
                check(sz.width() >= icon_w + 6
                          + item.fontMetrics.horizontalAdvance(
                                QStringLiteral("A&B")) + 20,
                      "menubar item width counts literal && ampersand");
            }
            appcfg::set_theme(v);
            check(appcfg::theme() == v,
                  "qlementine theme value persists in config");
        }
        QFile dlg_src(QStringLiteral(BPLC_REPO_DIR
                                     "/src/app/commconfigdialog.cpp"));
        check(dlg_src.open(QIODevice::ReadOnly | QIODevice::Text),
              "comm config dialog source readable for theme items");
        const QString dlg = QString::fromUtf8(dlg_src.readAll());
        check(dlg.count(QStringLiteral("cmb_theme->addItem")) == 5,
              "theme dropdown has five items");
        check(dlg.contains(QStringLiteral(
                  "cmb_theme->addItem(trl::L(\"Qlementine 深色\"), "
                  "QStringLiteral(\"qlementine-dark\"))")),
              "theme dropdown has qlementine-dark item");
        check(dlg.contains(QStringLiteral(
                  "cmb_theme->addItem(trl::L(\"Qlementine 浅色\"), "
                  "QStringLiteral(\"qlementine-light\"))")),
              "theme dropdown has qlementine-light item");
        check(dlg.contains(QStringLiteral(
                  "trl::register_en(\"Qlementine 深色\", \"Qlementine Dark\")"))
                  && dlg.contains(QStringLiteral(
                         "trl::register_en(\"Qlementine 浅色\", "
                         "\"Qlementine Light\")")),
              "qlementine theme items registered in English");
        // 切回深色:QSS 恢复、应用字体不再是 Inter(unpolish 恢复原字体)
        theme::apply(QStringLiteral("dark"));
        check(!app.styleSheet().isEmpty(),
              "switching back to dark restores stylesheet");
        check(app.font().family() != QStringLiteral("Inter"),
              "switching back to dark restores app font");
        appcfg::set_theme(QStringLiteral("auto"));
    }

    // ---- 主工具栏过滤/跳转标签:四主题下文字须与底色拉开对比
    //      (工具栏 QLabel 前景角色默认 ButtonText,Qlementine 下
    //      与底色同色不可见,真实接线显式 WindowText) ----
    {
        for (const char* name :
             {"dark", "light", "qlementine-dark", "qlementine-light"}) {
            theme::apply(QString::fromLatin1(name));
            QMainWindow win;
            QToolBar* bar = win.addToolBar(QStringLiteral("Main"));
            auto* lab = new QLabel(QString::fromUtf8("  显示过滤器:"), bar);
            lab->setForegroundRole(QPalette::WindowText);
            bar->addWidget(lab);
            bar->addWidget(new QLineEdit(bar));
            auto* lab2 = new QLabel(QString::fromUtf8("  跳转帧:"), bar);
            lab2->setForegroundRole(QPalette::WindowText);
            bar->addWidget(lab2);
            win.resize(640, 120);
            win.show();
            app.processEvents();
            const QImage img = win.grab().toImage();
            for (QLabel* l : {lab, lab2}) {
                const QRect r(l->mapTo(&win, QPoint(0, 0)), l->size());
                const QColor bg = img.pixelColor(r.topLeft() + QPoint(1, 1));
                int strong = 0;
                for (int y = r.top(); y < r.bottom(); ++y)
                    for (int x = r.left(); x < r.right(); ++x) {
                        const QColor px = img.pixelColor(x, y);
                        if (std::abs(px.lightness() - bg.lightness()) > 60)
                            ++strong;
                    }
                check(strong > 20,
                      "toolbar filter/goto label text contrasts with bg");
            }
        }
        theme::apply(QStringLiteral("dark"));
    }

    // ---- 拓扑 HUD 设置弹出卡片:只建一次跨四主题切换,底色与标题
    //      文字须跟随主题(自带样式表时切 Qlementine 深色后调色板
    //      冻结浅色,卡片白底文字近乎不可见;真实卡片为 QFrame
    //      StyledPanel 无自带样式表,深/浅靠全局 QSS 规则) ----
    {
        QWidget parent;
        parent.resize(500, 300);
        parent.show();
        auto* card = new QFrame(&parent, Qt::Popup);
        card->setObjectName(QStringLiteral("hudControlCard"));
        card->setFrameShape(QFrame::StyledPanel);
        // 复刻真实 HudControlCard:透明底加半径 12 圆角遮罩裁四角
        card->resize(240, 190);
        {
            QPainterPath path;
            path.addRoundedRect(QRectF(card->rect()), 12, 12);
            card->setMask(QRegion(path.toFillPolygon().toPolygon()));
        }
        auto* lay = new QVBoxLayout(card);
        auto* title = new QLabel(QString::fromUtf8("HUD 设置"), card);
        title->setProperty("cardTitle", true);
        lay->addWidget(title);
        auto* hud_cb = new QCheckBox(QStringLiteral("HUD"), card);
        hud_cb->setChecked(true);
        lay->addWidget(hud_cb);
        auto* hud_mac_cb = new QCheckBox(QStringLiteral("HUD MAC"), card);
        lay->addWidget(hud_mac_cb);
        // 复刻真实透明度行:齿轮图标标签 + 滑杆 + 数值框
        auto* opacity_row = new QHBoxLayout();
        auto* gear_lab = new QLabel(card);
        QPixmap gear_px(18, 18);
        gear_px.fill(Qt::transparent);
        gear_lab->setPixmap(gear_px);
        opacity_row->addWidget(gear_lab);
        auto* opacity_slider = new QSlider(Qt::Horizontal, card);
        opacity_slider->setRange(30, 100);
        opacity_slider->setValue(67);
        opacity_row->addWidget(opacity_slider);
        auto* opacity_spin = new QSpinBox(card);
        opacity_spin->setRange(30, 100);
        opacity_spin->setValue(67);
        opacity_row->addWidget(opacity_spin);
        lay->addLayout(opacity_row);
        const struct { const char* name; bool dark; } card_themes[] = {
            {"dark", true}, {"light", false},
            {"qlementine-dark", true}, {"qlementine-light", false},
        };
        for (const auto& ct : card_themes) {
            theme::apply(QString::fromLatin1(ct.name));
            app.processEvents();
            card->show();
            app.processEvents();
            const QImage img = card->grab().toImage();
            const QColor bg = img.pixelColor(card->width() - 6,
                                             card->height() - 6);
            const QColor card_bg = topo_anim::hud_card_background_color();
            std::printf("hud card %s bg=%s\n", ct.name,
                        qPrintable(bg.name()));
            check((bg.lightness() < 128) == ct.dark,
                  "hud settings card bg follows theme");
            if (QString::fromLatin1(ct.name) == QLatin1String("dark"))
                check(card_bg == QColor(0x21, 0x2E, 0x3B),
                      "dark HUD card uses dedicated card background");
            if (QString::fromLatin1(ct.name) == QLatin1String("light"))
                check(card_bg == QColor(Qt::white),
                      "light HUD card uses dedicated card background");
            const QRect r(title->mapTo(card, QPoint(0, 0)), title->size());
            int strong = 0;
            for (int y = r.top(); y < r.bottom(); ++y)
                for (int x = r.left(); x < r.right(); ++x)
                    if (std::abs(img.pixelColor(x, y).lightness()
                                 - bg.lightness()) > 60)
                        ++strong;
            check(strong > 20, "hud settings card title contrasts with bg");
            if (QString::fromLatin1(ct.name) == QLatin1String("dark")) {
                // 深色卡上各行不得露上游窗口底色黑带:行内空白像素
                // 须与卡面同色(本体透明透出卡面)
                bool cb_rows_clear = true;
                for (QCheckBox* cb : {hud_cb, hud_mac_cb}) {
                    const QRect cr(cb->mapTo(card, QPoint(0, 0)),
                                   cb->size());
                    cb_rows_clear = cb_rows_clear
                        && img.pixelColor(cr.right() - 2,
                                          cr.center().y()) == bg;
                }
                check(cb_rows_clear,
                      "dark hud card checkbox rows show card bg, no black band");
                // 滑杆轨道上下空白同理:本体透明透出卡面
                const QRect sr(opacity_slider->mapTo(card, QPoint(0, 0)),
                               opacity_slider->size());
                const QRect gr(gear_lab->mapTo(card, QPoint(0, 0)),
                               gear_lab->size());
                check(img.pixelColor(sr.left() + 4, sr.top() + 1) == bg
                          && img.pixelColor(sr.left() + 4,
                                            sr.bottom() - 1) == bg,
                      "dark hud card slider row shows card bg, no black band");
                check(img.pixelColor(gr.topLeft() + QPoint(1, 1)) == bg,
                      "dark hud card gear label shows card bg, no black band");
                // 禁用态伪状态特异性更高:HUD 关时滑杆/标签禁用,
                // 黑带不得回来
                opacity_slider->setEnabled(false);
                gear_lab->setEnabled(false);
                app.processEvents();
                const QImage img_dis = card->grab().toImage();
                check(img_dis.pixelColor(sr.left() + 4, sr.top() + 1) == bg
                          && img_dis.pixelColor(sr.left() + 4,
                                                sr.bottom() - 1) == bg,
                      "dark hud card disabled slider shows card bg");
                check(img_dis.pixelColor(gr.topLeft() + QPoint(1, 1)) == bg,
                      "dark hud card disabled gear label shows card bg");
                opacity_slider->setEnabled(true);
                gear_lab->setEnabled(true);
                app.processEvents();
            }
            if (QString::fromLatin1(ct.name) == QLatin1String("light")) {
                // 浅色白卡上复选指示器须有框:勾选/未勾选左端
                // 指示器区均须有非白像素(此前 Fusion 白底白框)
                for (QCheckBox* cb : {hud_cb, hud_mac_cb}) {
                    const QRect cr(cb->mapTo(card, QPoint(0, 0)),
                                   cb->size());
                    int ink = 0;
                    for (int y = cr.top(); y < cr.bottom(); ++y)
                        for (int x = cr.left(); x < cr.left() + 18; ++x)
                            if (img.pixelColor(x, y).lightness() < 200)
                                ++ink;
                    check(ink > 10,
                          "light hud card checkbox indicator visible");
                }
                // 浅色滑杆轨道/把手须可见(主题变量色,不回落原生)
                const QRect sr(opacity_slider->mapTo(card, QPoint(0, 0)),
                               opacity_slider->size());
                int ink = 0;
                for (int y = sr.top(); y < sr.bottom(); ++y)
                    for (int x = sr.left(); x < sr.right(); ++x)
                        if (img.pixelColor(x, y).lightness() < 200)
                            ++ink;
                check(ink > 20, "light hud card slider groove/handle visible");
            }
            // 圆角:遮罩四角外、中心与边中点内(grab 不受遮罩影响,
            // 故量遮罩几何;真实屏幕四角透出下层)
            const QRegion mask = card->mask();
            check(!mask.contains(QPoint(0, 0))
                      && !mask.contains(QPoint(card->width() - 1, 0))
                      && !mask.contains(QPoint(0, card->height() - 1))
                      && !mask.contains(QPoint(card->width() - 1,
                                               card->height() - 1))
                      && mask.contains(QPoint(card->width() / 2,
                                              card->height() / 2)),
                  "hud settings card corners rounded clear");
            check(img.pixelColor(card->width() / 2, 2).alpha() > 200,
                  "hud settings card top edge painted");
            card->hide();
            app.processEvents();
        }
        theme::apply(QStringLiteral("dark"));
        auto read_src = [](const char* rel) {
            QFile f(QStringLiteral(BPLC_REPO_DIR "/")
                    + QString::fromLatin1(rel));
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
                return QString();
            return QString::fromUtf8(f.readAll());
        };
        const QString topo_src = read_src("src/topo/topo_window.cpp");
        check(topo_src.contains(QStringLiteral(
                  "auto* hud_card = new HudControlCard(this)")),
              "hud card real wiring is rounded card class");
        check(topo_src.contains(QStringLiteral("WA_TranslucentBackground"))
                  && topo_src.contains(QStringLiteral("addRoundedRect")),
              "hud card rounded mask wiring present");
        check(topo_src.contains(QStringLiteral(
                  "topo_anim::hud_card_background_color()"))
                  && topo_src.contains(QStringLiteral(
                      "topo_anim::hud_card_border_color()"))
                  && !topo_src.contains(QStringLiteral(
                      "#include \"app_theme.h\"")),
              "hud card painter uses injected card colors, no app dep");
        const QString theme_src = read_src("src/app/app_theme.cpp");
        check(theme_src.contains(QStringLiteral("card_bg(true).name()"))
                  && theme_src.contains(QStringLiteral(
                      "card_border(false).name()"))
                  && theme_src.contains(QStringLiteral(
                      "topo_anim::set_hud_card_colors(card_bg(true)"))
                  && !theme_src.contains(QStringLiteral("sub(\"@CARD@\""))
                  && !theme_src.contains(QStringLiteral("sub(\"@BORDER@\"")),
              "card colors single source for qss and hud painter");
        check(!topo_src.contains(QStringLiteral("hud_card->setStyleSheet")),
              "hud card has no own stylesheet freezing palette");
        check(read_src("src/app/app_theme.cpp").contains(
                  QStringLiteral("QFrame#hudControlCard")),
              "global qss has hud card theme rule");
        check(topo_src.contains(QStringLiteral(
                  "trl::L(\"%1 条在途\").arg(total)")),
              "hud panel title is in-flight count only");
        check(!topo_src.contains(QStringLiteral("帧动画 · %1 条在途")),
              "hud panel title has no frame-animation wording");
    }

    // ---- 状态栏总数口径:MSDU 完整数是已计帧子集,不进总数。
    //      复刻实测数:分项合计 2457、MSDU 347,旧口径 Total 2804 ----
    {
        FrameStatistics stats;
        using Key = FrameStatistics::Key;
        stats.increment(Key::KEY_BEACON_HPLC, 1000);
        stats.increment(Key::KEY_SOF_HPLC, 1000);
        stats.increment(Key::KEY_ACK_HPLC, 300);
        stats.increment(Key::KEY_COORD_HPLC, 100);
        stats.increment(Key::KEY_DROPPED, 57);
        stats.increment(Key::KEY_MSDU_COMPLETE, 347);
        check(stats.total() == 2457,
              "status total excludes msdu-complete subset");
        check(FrameStatistics::total_of(stats.snapshot()) == 2457,
              "status total_of snapshot excludes msdu-complete subset");
        stats.increment(Key::KEY_OTHER, 3);
        check(stats.total() == 2460,
              "status total still counts other frames");
        QFile f(QStringLiteral(BPLC_REPO_DIR "/src/app/mainwindow.cpp"));
        const QString mw = f.open(QIODevice::ReadOnly | QIODevice::Text)
            ? QString::fromUtf8(f.readAll()) : QString();
        check(mw.contains(QStringLiteral(
                  "FrameStatistics::total_of(snap)")),
              "status bar total uses shared total_of wiring");
        check(!mw.contains(QStringLiteral("total += it.value()")),
              "status bar no raw snapshot sum double counting msdu");
    }

    std::printf("toolbar_serial_probe: %s (%d checks, %d failures)\n",
                g_failures == 0 ? "OK" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
