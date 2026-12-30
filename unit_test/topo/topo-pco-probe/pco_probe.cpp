// 邻居明细弹窗 PCO 行显著标记回归探针(只读验证,不改产品代码)。
// 场景:STA 5 的代理为 TEI 2(PCO),邻居 {2,3,4};STA 3 的代理为 CCO(1)但不在其邻居 {4,5} 内。
// 断言:
//  A(浅色主题):STA 5 弹窗中 TEI 2 行整行加粗 + 前景深琥珀(176,90,0),
//    TEI 格提示为 PCO 说明,可靠度格保留评分公式提示;TEI 3/4 行不加粗、无前景色。
//  B:STA 3 弹窗中无任何加粗行(代理不在邻居内)。
//  C(深色主题):STA 5 弹窗中 TEI 2 行为亮琥珀(255,183,77) + 加粗。
//  D:邻居表列随全部邻居自动扩展不封顶(增量量宽定宽,非 Stretch 拉满,
//    非 ResizeToContents 全行回调量宽),列宽够富文本理想宽不换行。
//  E:千节点增量量宽:重复重建列宽稳定;单行邻居增删列宽随之伸缩
//    (最大值按可见行重算,不是只涨不落);打印重复重建耗时。
#include "topo_window.h"
#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QTextDocument>
#include <QHeaderView>
#include <QMetaObject>
#include <QPalette>
#include <QStandardItemModel>
#include <QTableView>
#include <cstdio>

static int g_fail = 0;
#define CHECK(cond, ...) do { \
    if (cond) { printf("PASS: "); printf(__VA_ARGS__); printf("\n"); } \
    else { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); ++g_fail; } } while (0)

static TopoNode make_node(quint16 tei, quint64 mac, quint16 parent) {
    TopoNode n;
    n.tei = tei;
    n.mac = mac;
    n.parent_tei = parent;
    return n;
}

// 在指定窗口的邻居弹窗中找 TEI 列文本为 tei_text 的行号,找不到返回 -1
static int find_row_by_tei(QStandardItemModel* m, const QString& tei_text) {
    for (int r = 0; r < m->rowCount(); ++r) {
        QStandardItem* it = m->item(r, 0);
        if (it && it->text() == tei_text) return r;
    }
    return -1;
}

// 打开某 STA 的邻居弹窗并返回其 QTableView(未找到返回 nullptr)
static QTableView* open_neighbor_dialog(TopoWindow& win, QTableView* teimac, quint16 sta_tei) {
    QStandardItemModel* tm = qobject_cast<QStandardItemModel*>(teimac->model());
    if (!tm) return nullptr;
    int row = -1;
    for (int r = 0; r < tm->rowCount(); ++r) {
        QStandardItem* it = tm->item(r, 0);
        if (it && it->data(Qt::UserRole).toUInt() == sta_tei) { row = r; break; }
    }
    if (row < 0) return nullptr;
    const QModelIndex idx = tm->index(row, 7);
    const bool ok = QMetaObject::invokeMethod(&win, "on_teimac_double_clicked",
                                              Q_ARG(QModelIndex, idx));
    if (!ok) return nullptr;
    // 取最新弹出的邻居弹窗(标题含"邻居表"且含该 STA 的 TEI)
    QTableView* found = nullptr;
    const QString want = QStringLiteral("TEI=%1").arg(sta_tei);
    for (QDialog* d : win.findChildren<QDialog*>()) {
        if (d->windowTitle().contains(QStringLiteral("邻居表")) &&
            d->windowTitle().contains(want))
            found = d->findChild<QTableView*>();
    }
    return found;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);

    QHash<quint32, TopoState> states;
    TopoState st;
    st.nid = 1;
    st.nodes.insert(1, make_node(1, 0xAABBCCDDEE01ULL, 0));        // CCO,parent=0(根)
    st.nodes.insert(2, make_node(2, 0xAABBCCDDEE02ULL, 1));        // PCO,parent=CCO
    st.nodes.insert(5, make_node(5, 0xAABBCCDDEE05ULL, 2));        // STA 5,parent=PCO 2
    st.nodes.insert(3, make_node(3, 0xAABBCCDDEE03ULL, 1));        // STA 3,parent=CCO
    st.nodes.insert(4, make_node(4, 0xAABBCCDDEE04ULL, 2));        // STA 4,parent=PCO 2
    st.neighbors.insert(5, QVector<quint16>{2, 3, 4});
    st.neighbors.insert(3, QVector<quint16>{4, 5});
    states.insert(1, st);

    TopoWindow win;
    win.set_live_states(states);
    win.refresh_nids();
    win.set_current_nid(1);

    // 定位 TEI-MAC 表(8 列的那张)
    QTableView* teimac = nullptr;
    for (QTableView* v : win.findChildren<QTableView*>()) {
        if (v->model() && v->model()->columnCount() == 8) teimac = v;
    }
    CHECK(teimac != nullptr, "找到 TEI-MAC 表");
    if (!teimac) { printf("RESULT: %d failures\n", g_fail + 1); return 1; }

    // ---- Case A:浅色主题,STA 5 ----
    QTableView* viewA = open_neighbor_dialog(win, teimac, 5);
    CHECK(viewA != nullptr, "STA 5 邻居弹窗已打开");
    if (viewA) {
        auto* m = qobject_cast<QStandardItemModel*>(viewA->model());
        CHECK(m != nullptr && m->columnCount() == 12, "弹窗模型 12 列");
        const int r_pco = find_row_by_tei(m, QStringLiteral("2"));
        const int r_ord = find_row_by_tei(m, QStringLiteral("3"));
        CHECK(r_pco >= 0, "PCO 行(TEI 2)存在");
        CHECK(r_ord >= 0, "普通行(TEI 3)存在");
        if (r_pco >= 0) {
            bool all_bold = true, all_amber = true;
            for (int c = 0; c < m->columnCount(); ++c) {
                QStandardItem* it = m->item(r_pco, c);
                if (!it->font().bold()) all_bold = false;
                if (it->foreground().color() != QColor(176, 90, 0)) all_amber = false;
            }
            CHECK(all_bold, "PCO 行整行加粗(浅色)");
            CHECK(all_amber, "PCO 行整行深琥珀(176,90,0)(浅色)");
            CHECK(m->item(r_pco, 0)->toolTip() == QStringLiteral("本站点的代理 (PCO)"),
                  "PCO 行 TEI 格提示为 PCO 说明");
            CHECK(m->item(r_pco, 11)->toolTip().contains(QStringLiteral("权重")),
                  "PCO 行可靠度格保留评分公式提示(未被 PCO 提示覆盖)");
        }
        if (r_ord >= 0) {
            bool any_bold = false, any_fg = false;
            for (int c = 0; c < m->columnCount(); ++c) {
                QStandardItem* it = m->item(r_ord, c);
                if (it->font().bold()) any_bold = true;
                if (it->foreground().style() != Qt::NoBrush) any_fg = true;
            }
            CHECK(!any_bold, "普通行(TEI 3)不加粗");
            CHECK(!any_fg, "普通行(TEI 3)无前景色");
        }
    }

    // ---- Case B:STA 3(代理 CCO 不在邻居内) ----
    QTableView* viewB = open_neighbor_dialog(win, teimac, 3);
    CHECK(viewB != nullptr, "STA 3 邻居弹窗已打开");
    if (viewB) {
        auto* m = qobject_cast<QStandardItemModel*>(viewB->model());
        bool any_bold = false;
        for (int r = 0; r < m->rowCount(); ++r)
            for (int c = 0; c < m->columnCount(); ++c)
                if (m->item(r, c)->font().bold()) any_bold = true;
        CHECK(!any_bold, "STA 3 弹窗无加粗行(代理不在邻居内)");
    }

    // ---- Case C:深色主题,STA 5 ----
    {
        QPalette dark;
        dark.setColor(QPalette::Base, QColor(30, 30, 30));
        dark.setColor(QPalette::Window, QColor(53, 53, 53));
        dark.setColor(QPalette::WindowText, Qt::white);
        dark.setColor(QPalette::Text, Qt::white);
        QApplication::setPalette(dark);
    }
    QTableView* viewC = open_neighbor_dialog(win, teimac, 5);
    CHECK(viewC != nullptr, "深色主题下 STA 5 邻居弹窗已打开");
    if (viewC) {
        auto* m = qobject_cast<QStandardItemModel*>(viewC->model());
        // 取最后一个 TEI=5 弹窗的视图即本次新建的(浅色那张仍在,须区分):
        // open_neighbor_dialog 返回的是标题匹配的最后一张,此处直接用返回的视图
        const int r_pco = find_row_by_tei(m, QStringLiteral("2"));
        CHECK(r_pco >= 0, "深色 PCO 行(TEI 2)存在");
        if (r_pco >= 0) {
            bool all_bold = true, all_amber = true;
            for (int c = 0; c < m->columnCount(); ++c) {
                QStandardItem* it = m->item(r_pco, c);
                if (!it->font().bold()) all_bold = false;
                if (it->foreground().color() != QColor(255, 183, 77)) all_amber = false;
            }
            CHECK(all_bold, "PCO 行整行加粗(深色)");
            CHECK(all_amber, "PCO 行整行亮琥珀(255,183,77)(深色)");
        }
    }

    // ---- Case D:邻居表列随全部邻居内容自动扩展,不拉伸占满剩余宽度 ----
    // 短内容(邻居 {2,3,4} / "-")时列宽只够内容,表头条在末列收尾,
    // 窗口变宽列宽不变;邻居极多时全部显示、列宽越过旧封顶 640 继续
    // 扩展,超出视口横向滚动。
    {
        win.resize(1600, 800);
        win.show();
        QApplication::processEvents();
        QHeaderView* hh = teimac->horizontalHeader();
        const int w_short = hh->sectionSize(7);
        printf("neighbor col short width=%d mode=%d header_length=%d viewport=%d\n",
               w_short, int(hh->sectionResizeMode(7)), hh->length(),
               teimac->viewport()->width());
        CHECK(hh->sectionResizeMode(7) == QHeaderView::Interactive,
              "邻居表列增量量宽定宽(非 Stretch 拉满,非 ResizeToContents 全行回调)");
        CHECK(w_short > 0 && w_short < 200,
              "短内容邻居表列宽只够内容(%d<200)", w_short);
        CHECK(hh->length() < teimac->viewport()->width(),
              "表头条在末列收尾,不填满视口(%d<%d)",
              hh->length(), teimac->viewport()->width());
        win.resize(2200, 800);
        QApplication::processEvents();
        CHECK(hh->sectionSize(7) == w_short,
              "窗口变宽邻居表列宽不变(%d==%d)", hh->sectionSize(7), w_short);

        QHash<quint32, TopoState> states2;
        TopoState st2;
        st2.nid = 2;
        st2.nodes.insert(1, make_node(1, 0xAABBCCDDEE01ULL, 0));
        st2.nodes.insert(5, make_node(5, 0xAABBCCDDEE05ULL, 1));
        QVector<quint16> many;
        for (quint16 t = 100; t < 400; ++t) many.append(t);
        st2.neighbors.insert(5, many);
        states2.insert(2, st2);
        win.set_live_states(states2);
        win.set_current_nid(2);
        QApplication::processEvents();
        printf("neighbor col long width=%d mode=%d\n",
               hh->sectionSize(7), int(hh->sectionResizeMode(7)));
        // 全部 300 个邻居都显示(不折叠前 3 加计数),列宽随内容自动
        // 扩展越过旧封顶 640;增量量宽定宽不被钳回上限。
        CHECK(hh->sectionResizeMode(7) == QHeaderView::Interactive,
              "邻居极多时仍增量量宽自动扩展(非上限钳制)");
        CHECK(hh->sectionSize(7) > 640,
              "邻居极多时列宽越过旧封顶 640 继续扩展(%d>640)", hh->sectionSize(7));
        {
            QString cell;
            QStandardItemModel* m = qobject_cast<QStandardItemModel*>(teimac->model());
            for (int r = 0; r < m->rowCount(); ++r)
                if (m->item(r, 0)->text() == QStringLiteral("5"))
                    cell = m->item(r, 7)->text();
            CHECK(cell.contains(QStringLiteral("TEI399")) &&
                  !cell.contains(QStringLiteral("(+")),
                  "邻居全部显示不折叠(末个 TEI399 在格内,无 (+N))");
            // 纯文本分词量宽须够富文本理想宽(量短了绘制换行),且不
            // 明显过量(整串度量会短约 2%,逐词度量应与理想宽对齐)
            QTextDocument doc;
            doc.setHtml(cell);
            doc.setDefaultFont(teimac->font());
            const double ideal = doc.idealWidth();
            printf("neighbor col long ideal=%.1f section=%d\n",
                   ideal, hh->sectionSize(7));
            CHECK(hh->sectionSize(7) >= ideal &&
                  hh->sectionSize(7) < ideal + 80,
                  "列宽够富文本理想宽且不过量(%d vs %.1f)",
                  hh->sectionSize(7), ideal);
        }
        for (QDialog* d : win.findChildren<QDialog*>()) d->close();
        win.hide();
        QApplication::processEvents();
    }

    // ---- Case E:千节点增量量宽(只量变化行,最大值随增删伸缩) ----
    {
        auto make_states = [](quint32 nid, int sta5_neighbors) {
            QHash<quint32, TopoState> states;
            TopoState st;
            st.nid = nid;
            for (quint16 t = 1; t <= 1000; ++t)
                st.nodes.insert(t, make_node(t, 0xAABBCCDDEE00ULL + t, 1));
            for (quint16 t = 2; t <= 1000; ++t) {
                QVector<quint16> nbs;
                for (int j = 0; j < 50; ++j)
                    nbs.append(quint16(1000 + (t * 7 + j) % 500));
                st.neighbors.insert(t, nbs);
            }
            QVector<quint16> many;
            for (int j = 0; j < sta5_neighbors; ++j)
                many.append(quint16(100 + j));
            st.neighbors.insert(5, many);
            states.insert(nid, st);
            return states;
        };
        QHeaderView* hh = teimac->horizontalHeader();
        win.show();
        win.set_live_states(make_states(3, 300));
        win.set_current_nid(3);
        QApplication::processEvents();
        const int w_long = hh->sectionSize(7);
        printf("neighbor col 1000-node width=%d\n", w_long);
        CHECK(w_long > 640, "千节点最长行列宽不封顶(%d>640)", w_long);

        // 同内容重复重建(模拟每 200ms 刷新):列宽稳定,打印耗时。
        // 先保活一份邻居格文本:缓存复用则重建后同址(隐式共享),
        // 重拼则旧串保活期间新分配不可能同址,确定性证明没重拼。
        QString cell_before;
        {
            QStandardItemModel* m =
                qobject_cast<QStandardItemModel*>(teimac->model());
            for (int r = 0; r < m->rowCount(); ++r)
                if (m->item(r, 0)->text() == QStringLiteral("5"))
                    cell_before = m->item(r, 7)->text();
        }
        QElapsedTimer timer;
        timer.start();
        constexpr int kRebuilds = 20;
        for (int i = 0; i < kRebuilds; ++i)
            QMetaObject::invokeMethod(&win, "on_teimac_search",
                                      Q_ARG(QString, QString()));
        const qint64 elapsed = timer.elapsed();
        printf("neighbor rebuild x%d: %lld ms total, %.1f ms each\n",
               kRebuilds, (long long)elapsed,
               double(elapsed) / kRebuilds);
        CHECK(hh->sectionSize(7) == w_long,
              "同内容重复重建列宽稳定(%d==%d)", hh->sectionSize(7), w_long);
        // 耗时阈值:未变行复用 HTML/量宽缓存后,千节点每轮重建须
        // 远低于 200ms 刷新周期;阈值取每轮 150ms(总量 3s,本机共享CPU实测 55-127ms),给慢
        // CI 留足余量,只拦全量拼 HTML/富文本量宽级回归(旧单遍
        // 约 1s 量级,20 轮将超阈值一个数量级)。
        CHECK(elapsed < kRebuilds * 150,
              "千节点同内容重建耗时阈值(%lldms<%dms)",
              (long long)elapsed, kRebuilds * 150);
        {
            QString cell_after;
            QStandardItemModel* m =
                qobject_cast<QStandardItemModel*>(teimac->model());
            for (int r = 0; r < m->rowCount(); ++r)
                if (m->item(r, 0)->text() == QStringLiteral("5"))
                    cell_after = m->item(r, 7)->text();
            CHECK(!cell_before.isEmpty()
                      && cell_after.constData() == cell_before.constData(),
                  "未变行邻居HTML缓存复用同址(未重拼)");
        }

        // 最长行邻居骤减:列宽随之收缩(最大值重算,非只涨不落)
        win.set_live_states(make_states(4, 2));
        win.set_current_nid(4);
        QApplication::processEvents();
        const int w_shrunk = hh->sectionSize(7);
        printf("neighbor col shrunk width=%d\n", w_shrunk);
        CHECK(w_shrunk < w_long / 2,
              "最长行邻居减少后列宽收缩(%d<%d)", w_shrunk, w_long / 2);

        // 单行邻居再增:列宽重新扩展越过原最长
        win.set_live_states(make_states(5, 400));
        win.set_current_nid(5);
        QApplication::processEvents();
        printf("neighbor col regrown width=%d\n", hh->sectionSize(7));
        CHECK(hh->sectionSize(7) > w_long,
              "单行邻居增加后列宽再扩展(%d>%d)", hh->sectionSize(7), w_long);
        win.hide();
        QApplication::processEvents();
    }

    printf("RESULT: %d failures\n", g_fail);
    return g_fail ? 1 : 0;
}
