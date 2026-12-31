/// @file main.cpp
/// @brief 输入框历史探针:纯逻辑(上限10/去重/草稿/端点)+ 控件上下键回显
/// @details 用法: input_history_probe [截图.png]
///          给路径时额外渲染过滤/跳转两框回显形态并存图(不计断言)。
#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdio>

#include "historyedit.h"
#include "inputhistory.h"

static int g_checks = 0;
static int g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; \
    std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); } } while (0)

static void key(QWidget* w, int k) {
    QKeyEvent e(QEvent::KeyPress, k, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QString out;

    // 纯逻辑:入栈/去空白/空不入
    InputHistory h;
    CHECK(!h.previous(QString(), &out));
    CHECK(!h.next(&out));
    h.record(QStringLiteral("  Beacon "));
    h.record(QString());
    h.record(QStringLiteral("   "));
    CHECK(h.entries() == QStringList{QStringLiteral("Beacon")});
    h.record(QStringLiteral("sta-3"));
    h.record(QStringLiteral("msg:Assoc"));
    CHECK(h.entries().size() == 3);

    // 浏览:草稿保存、上走、下走、越过最新恢复草稿、端点停住
    CHECK(h.previous(QStringLiteral("draft"), &out) && out == QStringLiteral("msg:Assoc"));
    CHECK(h.previous(out, &out) && out == QStringLiteral("sta-3"));
    CHECK(h.previous(out, &out) && out == QStringLiteral("Beacon"));
    CHECK(!h.previous(out, &out));  // 已到最旧
    CHECK(h.next(&out) && out == QStringLiteral("sta-3"));
    CHECK(h.next(&out) && out == QStringLiteral("msg:Assoc"));
    CHECK(h.next(&out) && out == QStringLiteral("draft"));  // 恢复草稿
    CHECK(!h.next(&out));  // 未浏览

    // 去重:重复应用移到最新,不留两份
    h.record(QStringLiteral("Beacon"));
    CHECK(h.entries() == (QStringList{QStringLiteral("sta-3"),
                                      QStringLiteral("msg:Assoc"),
                                      QStringLiteral("Beacon")}));

    // 上限 10 条:第 11 条挤掉最旧
    InputHistory cap;
    for (int i = 1; i <= 11; ++i) cap.record(QString::number(i));
    CHECK(cap.entries().size() == InputHistory::kMaxEntries);
    CHECK(cap.entries().first() == QStringLiteral("2"));
    CHECK(cap.entries().last() == QStringLiteral("11"));

    // 控件:上下键回显、手工编辑复位、两框独立
    HistoryLineEdit filter, go;
    filter.setText(QStringLiteral("Beacon"));
    filter.record_current();
    filter.setText(QStringLiteral("sta-3"));
    filter.record_current();
    filter.clear();
    key(&filter, Qt::Key_Up);
    CHECK(filter.text() == QStringLiteral("sta-3"));
    key(&filter, Qt::Key_Up);
    CHECK(filter.text() == QStringLiteral("Beacon"));
    key(&filter, Qt::Key_Down);
    CHECK(filter.text() == QStringLiteral("sta-3"));
    key(&filter, Qt::Key_Down);
    CHECK(filter.text().isEmpty());  // 草稿为空
    go.setText(QStringLiteral("42"));
    go.record_current();
    go.clear();
    key(&go, Qt::Key_Up);
    CHECK(go.text() == QStringLiteral("42"));
    CHECK(filter.history().entries().size() == 2);  // 两框互不串

    // 手工编辑复位:真实按键打字触发 textEdited(setText 不触发,测不到)
    key(&filter, Qt::Key_Up);   // sta-3
    key(&filter, Qt::Key_Up);   // Beacon(浏览到最旧)
    CHECK(filter.text() == QStringLiteral("Beacon"));
    QKeyEvent typed(QEvent::KeyPress, Qt::Key_X, Qt::NoModifier,
                    QStringLiteral("x"));
    QApplication::sendEvent(&filter, &typed);
    CHECK(filter.text() == QStringLiteral("Beaconx"));
    key(&filter, Qt::Key_Up);   // 复位后从最新开始,而非停在最旧
    CHECK(filter.text() == QStringLiteral("sta-3"));

    // 跨实例恢复运行期历史:回注全部条目,去重/上限口径同 record
    HistoryLineEdit reopened;
    reopened.seed_history(QStringLiteral("only-last"));
    reopened.seed_history_entries(filter.history().entries());
    CHECK(reopened.history().entries() == filter.history().entries());
    key(&reopened, Qt::Key_Up);
    CHECK(reopened.text() == QStringLiteral("sta-3"));

    // 启动种子:持久化最后一条可回显,空种子忽略
    HistoryLineEdit seeded;
    seeded.seed_history(QString());
    key(&seeded, Qt::Key_Up);
    CHECK(seeded.text().isEmpty());
    seeded.seed_history(QStringLiteral("last-one"));
    key(&seeded, Qt::Key_Up);
    CHECK(seeded.text() == QStringLiteral("last-one"));

    // 模板公共接口:回车入栈 + 落盘回调只收最后一条(实时搜索框口径)
    HistoryLineEdit live;
    QString persisted;
    live.set_on_commit([&persisted](const QString& v) { persisted = v; });
    live.commit_on_enter();
    live.setText(QStringLiteral("topo-q"));
    key(&live, Qt::Key_Return);
    CHECK(live.history().entries() == QStringList{QStringLiteral("topo-q")});
    CHECK(persisted == QStringLiteral("topo-q"));
    live.clear();
    key(&live, Qt::Key_Up);
    CHECK(live.text() == QStringLiteral("topo-q"));  // 回显触发 textChanged 实时应用

    std::printf("input_history_probe: %s (%d checks, %d failures)\n",
                g_fail ? "FAIL" : "OK", g_checks, g_fail);

    if (argc > 1) {  // 截图:两框各回显一条历史
        QWidget win;
        win.setWindowTitle(QStringLiteral("Input History"));
        auto* lay = new QVBoxLayout(&win);
        auto* f = new HistoryLineEdit(&win);
        f->setText(QStringLiteral("Beacon")); f->record_current();
        f->setText(QStringLiteral("msg:Assoc")); f->record_current();
        f->clear();
        key(f, Qt::Key_Up);  // 回显 msg:Assoc
        auto* g = new HistoryLineEdit(&win);
        g->setText(QStringLiteral("128")); g->record_current();
        g->setText(QStringLiteral("256")); g->record_current();
        g->clear();
        key(g, Qt::Key_Up);
        key(g, Qt::Key_Up);  // 回显 128
        lay->addWidget(new QLabel(QStringLiteral("显示过滤器 (↑/↓ 历史):"), &win));
        lay->addWidget(f);
        lay->addWidget(new QLabel(QStringLiteral("跳转帧 (↑/↓ 历史):"), &win));
        lay->addWidget(g);
        auto* t = new HistoryLineEdit(&win);
        t->seed_history(QStringLiteral("aa:bb:cc"));
        key(t, Qt::Key_Up);
        lay->addWidget(new QLabel(QStringLiteral("TOPO 搜索 (↑/↓ 历史):"), &win));
        lay->addWidget(t);
        auto* m = new HistoryLineEdit(&win);
        m->seed_history(QStringLiteral("coverage"));
        key(m, Qt::Key_Up);
        lay->addWidget(new QLabel(QStringLiteral("插件搜索 (↑/↓ 历史):"), &win));
        lay->addWidget(m);
        win.resize(460, 290);
        win.show();
        app.processEvents();
        win.grab().save(QString::fromLocal8Bit(argv[1]));
    }
    return g_fail ? 1 : 0;
}
