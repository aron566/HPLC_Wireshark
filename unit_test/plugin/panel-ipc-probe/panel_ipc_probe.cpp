/// @file panel_ipc_probe.cpp
/// @brief 3A 单实例收敛回归:面板经 PluginManager IPC 走 host 进程
///
/// @details 主进程不再有进程内第二份插件(LocalPluginEngine 已删):
///          面板喂帧/文本/帧选中/主题/reset 经新 MsgType 61-70 下发
///          host,host 回调 jumpToFrame/showTable/stats/diag 经 IPC
///          回到 manager 信号;plugin_loaded 面板创建信息由 manager
///          按清单 + Hello 实际图形能力组装(声明 graphics 但后端无
///          图形降级 stats);bus 只投递一次(含自寻址);native .so
///          不载入主进程(/proc/self/maps 无夹具库名)。
///          机制:探针自复制为 bplc-plugin-host,fake host 把收到的
///          面板消息逐行落盘 panel.txt,trigger.txt 触发 host→app
///          消息。夹具:panel-a(native+图形+topo)、panel-b(声明
///          图形但后端无图形→stats)、panel-c(纯分析 report,无
///          protocol_id,不收 PanelFrame)、broken(无效清单)。
///          预期输出 `RESULT: ALL PASS (0 failures)`,exit 0。

#include <QApplication>
#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QMap>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

#include "plugin_manager.h"
#include "plugin_ipc.h"
#include "../fake_host_proto.h"

namespace {

int g_checks = 0;
int g_fails = 0;

void check(const char* name, bool ok) {
    ++g_checks;
    if (!ok) ++g_fails;
    std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
}

void spin_for(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

template <typename Pred>
bool spin_until(Pred&& pred, int timeout_ms) {
    QElapsedTimer t;
    t.start();
    while (!pred()) {
        if (t.elapsed() > timeout_ms) return pred();
        spin_for(20);
    }
    return true;
}

bool write_file(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
           f.write(data) == data.size();
}

bool append_file(const QString& path, const QByteArray& data) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly | QIODevice::Append) &&
           f.write(data) == data.size();
}

QString read_file(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QString();
    return QString::fromUtf8(f.readAll());
}

int fake_host_main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    const QStringList a = QCoreApplication::arguments();
    const int si = a.indexOf(QStringLiteral("--socket"));
    const int pi = a.indexOf(QStringLiteral("--plugin"));
    if (si < 0 || pi < 0 || si + 1 >= a.size() || pi + 1 >= a.size()) return 2;
    const QString dir = a.at(pi + 1);
    QFile mf(dir + QStringLiteral("/plugin.json"));
    if (!mf.open(QIODevice::ReadOnly)) return 2;
    const QJsonObject m = QJsonDocument::fromJson(mf.readAll()).object();
    const QString log = dir + QStringLiteral("/panel.txt");

    QLocalSocket s;
    QByteArray rx;
    auto send = [&](plugin_ipc::MsgType t, const QByteArray& p) {
        const QByteArray f = plugin_ipc::encode_frame(static_cast<quint8>(t), p);
        if (f.isEmpty()) { app.exit(3); return; }
        s.write(f);
        s.flush();
    };
    QObject::connect(&s, &QLocalSocket::disconnected, &app,
                     &QCoreApplication::quit);
    QObject::connect(&s, &QLocalSocket::readyRead, [&]() {
        rx.append(s.readAll());
        for (;;) {
            QByteArray fr;
            const auto took = plugin_ipc::try_take_frame(rx, fr);
            if (took != plugin_ipc::FrameTake::Ok) {
                if (took == plugin_ipc::FrameTake::Bad) app.exit(3);
                return;
            }
            quint8 type = 0;
            QByteArray payload;
            QString err;
            if (!plugin_ipc::decode_frame(fr, &type, &payload, &err)) {
                app.exit(3);
                return;
            }
            const auto mt = static_cast<plugin_ipc::MsgType>(type);
            namespace pb = fake_host::pb;
            if (mt == plugin_ipc::MsgType::Ping) {
                send(plugin_ipc::MsgType::Pong, fake_host::make_pong(payload));
            } else if (mt == plugin_ipc::MsgType::PanelFrame) {
                pb::PanelFrame msg;
                if (!plugin_ipc::parse_message(payload, &msg)) return;
                append_file(log, QStringLiteral("frame|%1|%2\n")
                                     .arg(msg.frame().decoded_index())
                                     .arg(QString::fromLatin1(QByteArray(
                                              msg.frame().data().data(),
                                              int(msg.frame().data().size()))
                                              .toHex()))
                                     .toUtf8());
            } else if (mt == plugin_ipc::MsgType::TextRequest) {
                pb::TextRequest req;
                if (!plugin_ipc::parse_message(payload, &req)) return;
                append_file(log, QStringLiteral("text|%1\n")
                                     .arg(QString::fromStdString(req.function()))
                                     .toUtf8());
                pb::TextResponse resp;
                resp.set_seq(req.seq());
                if (req.function() == "bad") {
                    resp.set_ok(false);
                    resp.set_text("no such function");
                } else {
                    resp.set_ok(true);
                    resp.set_text("hello-text");
                }
                send(plugin_ipc::MsgType::TextResponse,
                     plugin_ipc::serialize_message(resp));
            } else if (mt == plugin_ipc::MsgType::FrameSelected) {
                pb::FrameSelected msg;
                if (!plugin_ipc::parse_message(payload, &msg)) return;
                append_file(log, QStringLiteral("selected|%1|%2\n")
                                     .arg(msg.frame_index())
                                     .arg(msg.force_history() ? 1 : 0)
                                     .toUtf8());
            } else if (mt == plugin_ipc::MsgType::UiEnvironment) {
                pb::UiEnvironment msg;
                if (!plugin_ipc::parse_message(payload, &msg)) return;
                append_file(log, QStringLiteral("env|%1|%2\n")
                                     .arg(msg.dark() ? 1 : 0)
                                     .arg(msg.english() ? 1 : 0)
                                     .toUtf8());
            } else if (mt == plugin_ipc::MsgType::PanelReset) {
                append_file(log, QByteArrayLiteral("panelreset\n"));
            } else if (mt == plugin_ipc::MsgType::RenderRequest) {
                pb::RenderRequest req;
                if (!plugin_ipc::parse_message(payload, &req)) return;
                append_file(log, QStringLiteral("render|%1x%2\n")
                                     .arg(req.width()).arg(req.height())
                                     .toUtf8());
                QImage img(2, 2, QImage::Format_ARGB32);
                img.fill(Qt::red);
                QByteArray png;
                QBuffer buf(&png);
                buf.open(QIODevice::WriteOnly);
                img.save(&buf, "PNG");
                pb::RenderResponse resp;
                resp.set_seq(req.seq());
                resp.set_ok(true);
                resp.set_image_png(png.constData(), size_t(png.size()));
                send(plugin_ipc::MsgType::RenderResponse,
                     plugin_ipc::serialize_message(resp));
            } else if (mt == plugin_ipc::MsgType::GraphicsEventMsg) {
                pb::GraphicsEventMsg msg;
                if (!plugin_ipc::parse_message(payload, &msg)) return;
                append_file(log, QByteArrayLiteral("gfxevent\n"));
                pb::EventAck ack;
                ack.set_seq(msg.seq());
                ack.set_needs_redraw(true);
                send(plugin_ipc::MsgType::EventAck,
                     plugin_ipc::serialize_message(ack));
            } else if (mt == plugin_ipc::MsgType::PluginMessage) {
                pb::PluginMessage msg;
                if (!plugin_ipc::parse_message(payload, &msg)) return;
                append_file(log, QStringLiteral("bus|%1|%2|%3\n")
                                     .arg(QString::fromStdString(msg.from()),
                                          QString::fromStdString(msg.topic()),
                                          QString::fromStdString(msg.payload()))
                                     .toUtf8());
            } else if (mt == plugin_ipc::MsgType::Shutdown) {
                app.quit();
            }
        }
    });
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, [&]() {
        const QString trig = dir + QStringLiteral("/trigger.txt");
        QFile f(trig);
        if (!f.open(QIODevice::ReadOnly)) return;
        const QStringList parts =
            QString::fromUtf8(f.readAll()).trimmed().split(QLatin1Char('|'));
        f.close();
        QFile::remove(trig);
        namespace pb = fake_host::pb;
        if (parts.value(0) == QStringLiteral("jump")) {
            pb::HostJumpToFrame msg;
            msg.set_frame_index(parts.value(1).toLongLong());
            send(plugin_ipc::MsgType::HostJumpToFrame,
                 plugin_ipc::serialize_message(msg));
        } else if (parts.value(0) == QStringLiteral("table")) {
            pb::HostShowTable msg;
            msg.set_title("Neighbors");
            msg.add_columns("TEI");
            msg.add_columns("MAC");
            auto* row = msg.add_rows();
            row->add_cells("2");
            row->add_cells("00:11");
            send(plugin_ipc::MsgType::HostShowTable,
                 plugin_ipc::serialize_message(msg));
        } else if (parts.value(0) == QStringLiteral("stats")) {
            pb::PluginStats msg;
            msg.set_accept(parts.value(1).toLongLong());
            msg.set_reject(parts.value(2).toLongLong());
            send(plugin_ipc::MsgType::PluginStats,
                 plugin_ipc::serialize_message(msg));
        } else if (parts.value(0) == QStringLiteral("diag")) {
            pb::DiagAlarms msg;
            auto* alarm = msg.add_alarms();
            alarm->set_frame_no(7);
            alarm->set_name("overheat");
            alarm->set_value("99");
            send(plugin_ipc::MsgType::DiagAlarms,
                 plugin_ipc::serialize_message(msg));
        } else if (parts.value(0) == QStringLiteral("bus") &&
                   parts.size() == 4) {
            pb::PluginMessage msg;
            msg.set_from(m.value(QStringLiteral("name")).toString().toStdString());
            msg.set_to(parts.at(1).toStdString());
            msg.set_topic(parts.at(2).toStdString());
            msg.set_payload(parts.at(3).toStdString());
            send(plugin_ipc::MsgType::PluginMessage,
                 plugin_ipc::serialize_message(msg));
        }
    });
    poll.start(50);

    s.connectToServer(a.at(si + 1));
    if (!s.waitForConnected(10000)) return 2;
    quint32 caps = 0;
    if (m.value(QStringLiteral("has_parser")).toBool())
        caps |= plugin_ipc::kCapabilityHasParser;
    if (m.value(QStringLiteral("subscribe_msdu_info")).toBool())
        caps |= plugin_ipc::kCapabilitySubscribeMsduInfo;
    fake_host::pb::Hello hello;
    if (!plugin_ipc::parse_message(
            fake_host::make_hello(
                m.value(QStringLiteral("name")).toString(),
                m.value(QStringLiteral("protocol_id")).toString(), caps),
            &hello))
        return 2;
    hello.set_has_graphics(m.value(QStringLiteral("fake_graphics")).toBool());
    send(plugin_ipc::MsgType::Hello, plugin_ipc::serialize_message(hello));
    return app.exec();
}

bool make_fixture(const QString& dir, const QByteArray& manifest,
                  const QString& entry) {
    QDir().mkpath(dir);
    return write_file(dir + QStringLiteral("/plugin.json"), manifest) &&
           write_file(dir + QLatin1Char('/') + entry,
                      QByteArrayLiteral("-- panel probe stub\n"));
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (qstrcmp(argv[i], "--socket") == 0) return fake_host_main(argc, argv);

    QApplication app(argc, argv);
    const QString host = QCoreApplication::applicationDirPath() +
                         QStringLiteral("/bplc-plugin-host");
    QFile::remove(host);
    check("fake host installed as bplc-plugin-host",
          QFile::copy(QCoreApplication::applicationFilePath(), host));
    QFile(host).setPermissions(QFile(host).permissions() |
                               QFileDevice::ExeOwner);

    QTemporaryDir tmp;
    check("temp dir valid", tmp.isValid());
    const QString plugins = tmp.path() + QStringLiteral("/plugins");
    const QString a_dir = plugins + QStringLiteral("/panel-a");
    const QString b_dir = plugins + QStringLiteral("/panel-b");
    const QString c_dir = plugins + QStringLiteral("/panel-c");
    const QString broken_dir = plugins + QStringLiteral("/broken");
    check("panel-a fixture", make_fixture(a_dir,
        R"({"api_version":1,"name":"panel-a","protocol_id":"PANEL_A","display_name":"面板 A","entry":"libpanel_a.so","runtime":"native","version":"1.0.0","has_parser":true,"graphics":true,"panel":"topo","fake_graphics":true})",
        QStringLiteral("libpanel_a.so")));
    check("panel-b fixture", make_fixture(b_dir,
        R"({"api_version":1,"name":"panel-b","protocol_id":"PANEL_B","display_name":"面板 B","entry":"parser.lua","runtime":"lua","version":"1.0.0","has_parser":true,"provides_windows":true,"graphics":true,"fake_graphics":false})",
        QStringLiteral("parser.lua")));
    check("panel-c fixture", make_fixture(c_dir,
        R"({"api_version":1,"name":"panel-c","display_name":"面板 C","entry":"report.lua","runtime":"lua","version":"1.0.0","panel":"report","panel_function":"get_report"})",
        QStringLiteral("report.lua")));
    QDir().mkpath(broken_dir);
    check("broken fixture", write_file(
        broken_dir + QStringLiteral("/plugin.json"),
        R"({"api_version":1,"name":"broken","entry":"nope.lua","runtime":"lua","version":"1.0.0"})"));

    auto& pm = PluginManager::instance();
    QMap<QString, PluginLoadedInfo> loaded;
    QObject::connect(&pm, &PluginManager::plugin_loaded,
                     [&](const PluginLoadedInfo& info) {
                         loaded.insert(info.plugin_id, info);
                     });
    bool load_finished = false;
    QObject::connect(&pm, &PluginManager::load_finished,
                     [&] { load_finished = true; });
    pm.load_all(plugins);
    check("load_finished after all ready/failed",
          spin_until([&] { return load_finished; }, 20000));
    check("panel-a loaded ok topo+graphics",
          loaded.value(QStringLiteral("panel-a")).ok &&
              loaded.value(QStringLiteral("panel-a")).panel ==
                  QStringLiteral("topo") &&
              loaded.value(QStringLiteral("panel-a")).has_graphics);
    check("panel-b graphics declared but backend none: stats downgrade",
          loaded.value(QStringLiteral("panel-b")).ok &&
              loaded.value(QStringLiteral("panel-b")).panel ==
                  QStringLiteral("stats") &&
              !loaded.value(QStringLiteral("panel-b")).has_graphics);
    check("panel-c pure analysis loaded report",
          loaded.value(QStringLiteral("panel-c")).ok &&
              loaded.value(QStringLiteral("panel-c")).panel ==
                  QStringLiteral("report") &&
              loaded.value(QStringLiteral("panel-c")).panel_function ==
                  QStringLiteral("get_report"));
    check("broken manifest reported as load failure",
          loaded.contains(QStringLiteral("broken")) &&
              !loaded.value(QStringLiteral("broken")).ok &&
              !loaded.value(QStringLiteral("broken")).error.isEmpty());
    check("loaded_plugins snapshot has 3 ready",
          pm.loaded_plugins(QStringList() << plugins).size() == 3);
    check("loaded_plugins dir filter excludes others",
          pm.loaded_plugins(QStringList() << tmp.path()).isEmpty());

    // native .so 不载入主进程:夹具库名不应出现在本进程映射里
    {
        QFile maps(QStringLiteral("/proc/self/maps"));
        const bool readable = maps.open(QIODevice::ReadOnly);
        check("native plugin .so not mapped into main process",
              !readable ||
                  !QString::fromUtf8(maps.readAll())
                       .contains(QStringLiteral("libpanel_a.so")));
    }

    const QString a_log = a_dir + QStringLiteral("/panel.txt");
    const QString b_log = b_dir + QStringLiteral("/panel.txt");
    const QString c_log = c_dir + QStringLiteral("/panel.txt");

    // 初始 UiEnvironment(HelloAck 后下发:缺省深色+中文)
    check("initial UiEnvironment delivered after hello",
          spin_until([&] {
              return read_file(a_log).contains(QStringLiteral("env|1|0"));
          }, 10000));

    // 面板喂帧:parser 插件收到(data=raw_wire),纯分析不收
    BplcFrame frame;
    frame.raw_wire = QByteArray::fromHex("3c01023e");
    frame.data = QByteArray::fromHex("0102");
    frame.decoded_index = 7;
    frame.decoded_epoch_ms = 123456;
    frame.arrival_us = 999;
    frame.meta.timestamp = 4242;
    pm.feed_frame(frame);
    check("PanelFrame to panel-a with raw_wire data + decoded_index",
          spin_until([&] {
              return read_file(a_log).contains(
                  QStringLiteral("frame|7|3c01023e"));
          }, 10000));
    check("PanelFrame to panel-b",
          spin_until([&] {
              return read_file(b_log).contains(QStringLiteral("frame|7|"));
          }, 10000));
    spin_for(500);
    check("pure analysis panel-c gets no PanelFrame",
          !read_file(c_log).contains(QStringLiteral("frame|")));

    // 文本请求经 IPC:成功/函数错误/未知插件
    QStringList texts;
    QObject::connect(&pm, &PluginManager::text_ready,
                     [&](const QString& pid, const QString& func,
                         const QString& text) {
                         texts << pid + QLatin1Char('|') + func +
                                      QLatin1Char('|') + text;
                     });
    pm.request_text(QStringLiteral("panel-c"), QStringLiteral("get_report"));
    check("text_ready via IPC",
          spin_until([&] {
              return texts.contains(
                  QStringLiteral("panel-c|get_report|hello-text"));
          }, 10000));
    pm.request_text(QStringLiteral("panel-c"), QStringLiteral("bad"));
    check("text error surfaces as ERROR",
          spin_until([&] {
              return texts.contains(
                  QStringLiteral("panel-c|bad|ERROR: no such function"));
          }, 10000));
    pm.request_text(QStringLiteral("no-such"), QStringLiteral("get_report"));
    check("text for unknown plugin still answered with ERROR",
          spin_until([&] {
              for (const QString& t : texts)
                  if (t.startsWith(QStringLiteral("no-such|")) &&
                      t.contains(QStringLiteral("ERROR:")))
                      return true;
              return false;
          }, 10000));

    // 渲染经 IPC(面板 topo 路径)+ 图形事件 ack
    bool render_ok = false;
    QSize render_size;
    pm.request_render_async(QStringLiteral("panel-a"), 320, 240, &app,
                            [&](quint64, bool ok, const QImage& img) {
                                render_ok = ok;
                                render_size = img.size();
                            });
    check("render via IPC returns image",
          spin_until([&] { return render_ok; }, 10000) &&
              render_size == QSize(2, 2));
    bool gfx_redraw = false;
    GraphicsEvent ge;
    ge.type = GraphicsEventType::MousePress;
    pm.send_graphics_event_async(QStringLiteral("panel-a"), ge, &app,
                                 [&](quint64, bool ok, bool redraw) {
                                     gfx_redraw = ok && redraw;
                                 });
    check("graphics event ack needs_redraw via IPC",
          spin_until([&] { return gfx_redraw; }, 10000));

    // 帧选中 + 主题/语言 + reset 广播
    pm.notify_frame_selected(9, true);
    check("FrameSelected broadcast",
          spin_until([&] {
              return read_file(a_log).contains(QStringLiteral("selected|9|1")) &&
                     read_file(c_log).contains(QStringLiteral("selected|9|1"));
          }, 10000));
    pm.set_ui_environment(false, true);
    check("UiEnvironment theme/language broadcast",
          spin_until([&] {
              return read_file(a_log).contains(QStringLiteral("env|0|1"));
          }, 10000));
    pm.reset_all();
    check("PanelReset broadcast",
          spin_until([&] {
              return read_file(a_log).contains(QStringLiteral("panelreset")) &&
                     read_file(c_log).contains(QStringLiteral("panelreset"));
          }, 10000));

    // host 回调:jump/table/stats/diag
    qint64 jumped = -1;
    QObject::connect(&pm, &PluginManager::host_jump_to_frame,
                     [&](qint64 idx) { jumped = idx; });
    QString table_title;
    QStringList table_cols;
    QList<QStringList> table_rows;
    QObject::connect(&pm, &PluginManager::host_show_table,
                     [&](const QString& t, const QStringList& c,
                         const QList<QStringList>& r) {
                         table_title = t;
                         table_cols = c;
                         table_rows = r;
                     });
    QStringList stats_seen;
    QObject::connect(&pm, &PluginManager::plugin_stats,
                     [&](const QString& pid, qint64 acc, qint64 rej) {
                         stats_seen << QStringLiteral("%1|%2|%3")
                                           .arg(pid).arg(acc).arg(rej);
                     });
    QStringList diag_seen;
    QObject::connect(&pm, &PluginManager::diag_alarms,
                     [&](const QString& pid,
                         const QList<PluginDiagAlarm>& alarms) {
                         for (const auto& a : alarms)
                             diag_seen << QStringLiteral("%1|%2|%3|%4")
                                              .arg(pid).arg(a.frame_no)
                                              .arg(a.name, a.value);
                     });
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("jump|42"));
    check("host jumpToFrame reaches manager signal",
          spin_until([&] { return jumped == 42; }, 10000));
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("table"));
    check("host showTable reaches manager signal intact",
          spin_until([&] { return table_title == QStringLiteral("Neighbors"); },
                     10000) &&
              table_cols == QStringList({QStringLiteral("TEI"),
                                         QStringLiteral("MAC")}) &&
              table_rows.size() == 1 &&
              table_rows.at(0) == QStringList({QStringLiteral("2"),
                                               QStringLiteral("00:11")}));
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("stats|3|1"));
    check("plugin stats signal",
          spin_until([&] {
              return stats_seen.contains(QStringLiteral("panel-a|3|1"));
          }, 10000));
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("diag"));
    check("diag alarms signal",
          spin_until([&] {
              return diag_seen.contains(
                  QStringLiteral("panel-a|7|overheat|99"));
          }, 10000));

    // bus 只回调一次:他寻址与自寻址各恰一次
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("bus|panel-b|greet|hi"));
    check("bus delivered once to panel-b",
          spin_until([&] {
              return read_file(b_log).count(
                         QStringLiteral("bus|panel-a|greet|hi")) == 1;
          }, 10000));
    write_file(a_dir + QStringLiteral("/trigger.txt"),
               QByteArrayLiteral("bus|panel-a|self|me"));
    check("bus self-addressed delivered exactly once",
          spin_until([&] {
              return read_file(a_log).count(
                         QStringLiteral("bus|panel-a|self|me")) == 1;
          }, 10000));
    spin_for(500);
    check("bus counts still exactly once after drain",
          read_file(b_log).count(QStringLiteral("bus|panel-a|greet|hi")) ==
                  1 &&
              read_file(a_log).count(QStringLiteral("bus|panel-a|self|me")) ==
                  1);

    check("manager idle after drain",
          spin_until([&] { return pm.is_idle(); }, 10000));

    pm.stop_all();
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    app.exec();
    QFile::remove(host);
    std::printf("\nRESULT: %s (%d failures)\n",
                g_fails ? "FAILURES" : "ALL PASS", g_fails);
    return g_fails ? 1 : 0;
}
