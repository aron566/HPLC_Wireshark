/// @file panel_ipc_probe.cpp
/// @brief 单实例收敛回归:面板经 PluginManager IPC 走 host 进程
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
///          第二阶段换真实 bplc-plugin-host(build.sh 拷为
///          real-bplc-plugin-host)+ JS 夹具:顶层 let/const/class
///          脚本 PanelReset 后可再初始化且状态清零;文本/渲染响应
///          超帧上限截断/失败回包、不断连不禁用;reset 重初始化
///          失败(脚本文件被换坏)插件被禁用且状态信号可见,不再
///          静默拒帧。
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
#include <atomic>
#include <cstdio>
#include <thread>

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
                // 旧 host 模拟:不识 TextRequest,收下不回(只会超时)
                if (m.value(QStringLiteral("fake_ignore_text")).toBool())
                    return;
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
                // fake_render_size:回一张与请求尺寸无关的实心大图
                // (实心 PNG 很小,走不到 1MiB 帧上限),用于验证主程序
                // 侧的渲染响应尺寸校验(解压炸弹防护)。
                const int fake_size =
                    m.value(QStringLiteral("fake_render_size")).toInt();
                if (fake_size > 0)
                    img = QImage(fake_size, fake_size, QImage::Format_ARGB32);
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

/// @brief worker 线程调一次 parse_via_plugin(GUI 线程泵事件循环等它)
bool parse_once(const QString& protocol_id, ParseResult* out) {
    std::atomic<bool> done{false};
    bool ok = false;
    std::thread th([&] {
        BplcFrame frame;
        MsduState msdu;
        ParseFilter filter;
        ok = PluginManager::instance().parse_via_plugin(
            protocol_id, frame, msdu, filter, out);
        done = true;
    });
    spin_until([&] { return done.load(); }, 30000);
    th.join();
    return ok;
}

}  // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (qstrcmp(argv[i], "--socket") == 0) return fake_host_main(argc, argv);

    QApplication app(argc, argv);
    const QString host = QCoreApplication::applicationDirPath() +
                         QStringLiteral("/bplc-plugin-host");
    // 故意先不放 host:下面第一轮加载验证"缺宿主"被逐个点名(见 host
    // missing 断言),之后才把本探针自身装成 fake host 再加载。
    QFile::remove(host);

    QTemporaryDir tmp;
    check("temp dir valid", tmp.isValid());
    const QString plugins = tmp.path() + QStringLiteral("/plugins");
    const QString a_dir = plugins + QStringLiteral("/panel-a");
    const QString b_dir = plugins + QStringLiteral("/panel-b");
    const QString c_dir = plugins + QStringLiteral("/panel-c");
    const QString d_dir = plugins + QStringLiteral("/panel-d");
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
    // panel-d:旧 host 形态——清单声明 topo 但 Hello 无 has_graphics
    // (fake_graphics 缺省 false),且不回 TextRequest
    check("panel-d fixture", make_fixture(d_dir,
        R"({"api_version":1,"name":"panel-d","display_name":"面板 D","entry":"old.lua","runtime":"lua","version":"1.0.0","panel":"topo","fake_ignore_text":true})",
        QStringLiteral("old.lua")));
    QDir().mkpath(broken_dir);
    check("broken fixture", write_file(
        broken_dir + QStringLiteral("/plugin.json"),
        R"({"api_version":1,"name":"broken","entry":"nope.lua","runtime":"lua","version":"1.0.0"})"));
    // panel-e:回 512x512 实心图(与请求尺寸无关),验证渲染响应尺寸校验
    const QString e_dir = plugins + QStringLiteral("/panel-e");
    check("panel-e fixture", make_fixture(e_dir,
        R"({"api_version":1,"name":"panel-e","protocol_id":"PANEL_E","display_name":"面板 E","entry":"bomb.lua","runtime":"lua","version":"1.0.0","graphics":true,"panel":"topo","fake_graphics":true,"fake_render_size":512})",
        QStringLiteral("bomb.lua")));

    auto& pm = PluginManager::instance();
    QMap<QString, PluginLoadedInfo> loaded;
    QObject::connect(&pm, &PluginManager::plugin_loaded,
                     [&](const PluginLoadedInfo& info) {
                         loaded.insert(info.plugin_id, info);
                     });
    int load_rounds = 0;
    QObject::connect(&pm, &PluginManager::load_finished,
                     [&] { ++load_rounds; });

    // 第一轮:exe 目录没有 bplc-plugin-host,每个有效清单都要点名缺失
    // 路径(而不是笼统的 "plugin host failed to start")。broken 夹具是
    // 清单无效失败,原因不同,不在此列。
    pm.load_all(plugins);
    check("load_finished with host missing",
          spin_until([&] { return load_rounds >= 1; }, 20000));
    bool host_missing_named = true;
    for (const QString& id : {QStringLiteral("panel-a"), QStringLiteral("panel-b"),
                              QStringLiteral("panel-c"), QStringLiteral("panel-d"),
                              QStringLiteral("panel-e")}) {
        const PluginLoadedInfo info = loaded.value(id);
        if (info.ok ||
            !info.error.contains(QStringLiteral("plugin host binary missing")) ||
            !info.error.contains(host))
            host_missing_named = false;
    }
    check("host missing named in every failure", host_missing_named);
    loaded.clear();

    // 第二轮:装 fake host(本探针自身)后重新加载,走正常路径
    check("fake host installed as bplc-plugin-host",
          QFile::copy(QCoreApplication::applicationFilePath(), host));
    QFile(host).setPermissions(QFile(host).permissions() |
                               QFileDevice::ExeOwner);
    pm.load_all(plugins);
    check("load_finished after all ready/failed",
          spin_until([&] { return load_rounds >= 2; }, 20000));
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
    check("panel-d old-host topo without has_graphics: stats downgrade",
          loaded.value(QStringLiteral("panel-d")).ok &&
              loaded.value(QStringLiteral("panel-d")).panel ==
                  QStringLiteral("stats") &&
              !loaded.value(QStringLiteral("panel-d")).has_graphics &&
              !pm.has_graphics(QStringLiteral("panel-d")) &&
              pm.has_graphics(QStringLiteral("panel-a")) &&
              !pm.has_graphics(QStringLiteral("panel-b")));
    check("loaded_plugins snapshot has 5 ready",
          pm.loaded_plugins(QStringList() << plugins).size() == 5);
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

    // DROP 帧不喂任何插件(单实例状态不被垃圾帧推进)
    BplcFrame drop = frame;
    drop.accepted = false;
    drop.decoded_index = 8;
    pm.feed_frame(drop);
    spin_for(500);
    check("DROP frame fed to nobody",
          !read_file(a_log).contains(QStringLiteral("frame|8|")) &&
              !read_file(b_log).contains(QStringLiteral("frame|8|")));

    // 生效解析器不收 PanelFrame(同帧已走 ParseRequest 记账,不靠
    // 回显键去重);其余解析器照收;取消生效后恢复。
    check("activate panel-a as effective parser",
          pm.notify_parser_activated(QStringLiteral("PANEL_A"),
                                     QStringLiteral("panel-a"), true));
    BplcFrame f9 = frame;
    f9.decoded_index = 9;
    pm.feed_frame(f9);
    check("non-effective panel-b still gets PanelFrame",
          spin_until([&] {
              return read_file(b_log).contains(QStringLiteral("frame|9|"));
          }, 10000));
    spin_for(500);
    check("effective parser panel-a gets no PanelFrame",
          !read_file(a_log).contains(QStringLiteral("frame|9|")));
    check("deactivate panel-a",
          pm.notify_parser_activated(QStringLiteral("PANEL_A"),
                                     QStringLiteral("panel-a"), false));
    BplcFrame f10 = frame;
    f10.decoded_index = 10;
    pm.feed_frame(f10);
    check("panel-a gets PanelFrame again after deactivate",
          spin_until([&] {
              return read_file(a_log).contains(QStringLiteral("frame|10|"));
          }, 10000));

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
    // 文本连败退避:同 func 立即重拉不发 IPC,回同一 ERROR 不刷屏;
    // 不同 func 不受影响;退避到期后才真正重试
    {
        const QString c_log_text = c_dir + QStringLiteral("/panel.txt");
        const int bad_ipc = read_file(c_log_text)
                                .count(QStringLiteral("text|bad"));
        const int bad_err = texts.count(
            QStringLiteral("panel-c|bad|ERROR: no such function"));
        for (int i = 0; i < 3; ++i)
            pm.request_text(QStringLiteral("panel-c"),
                            QStringLiteral("bad"));
        check("text failure backoff: cached ERROR, no extra IPC",
              spin_until(
                  [&] {
                      return texts.count(QStringLiteral(
                                 "panel-c|bad|ERROR: no such function")) >=
                             bad_err + 3;
                  },
                  2000) &&
                  read_file(c_log_text)
                          .count(QStringLiteral("text|bad")) == bad_ipc);
        spin_for(2300);  // 基础退避 2 s 到期
        pm.request_text(QStringLiteral("panel-c"), QStringLiteral("bad"));
        check("text failure backoff: retry reaches host after window",
              spin_until(
                  [&] {
                      return read_file(c_log_text)
                                 .count(QStringLiteral("text|bad")) ==
                             bad_ipc + 1;
                  },
                  5000));
    }
    // 旧 host 文本超时:首拉 5 s 超时 ERROR,紧接着重拉立即回同一
    // ERROR 且不发 IPC(不每秒刷屏/占用 host)
    {
        pm.request_text(QStringLiteral("panel-d"),
                        QStringLiteral("get_report"));
        check("old host text timeout surfaces ERROR",
              spin_until(
                  [&] {
                      for (const QString& t : texts)
                          if (t.startsWith(QStringLiteral("panel-d|")) &&
                              t.contains(QStringLiteral("ERROR:")))
                              return true;
                      return false;
                  },
                  10000));
        const int d_err = [&] {
            int n = 0;
            for (const QString& t : texts)
                if (t.startsWith(QStringLiteral("panel-d|"))) ++n;
            return n;
        }();
        pm.request_text(QStringLiteral("panel-d"),
                        QStringLiteral("get_report"));
        check("old host text retry in backoff: immediate ERROR, one IPC",
              spin_until(
                  [&] {
                      int n = 0;
                      for (const QString& t : texts)
                          if (t.startsWith(QStringLiteral("panel-d|"))) ++n;
                      return n >= d_err + 1;
                  },
                  2000) &&
                  read_file(d_dir + QStringLiteral("/panel.txt"))
                          .count(QStringLiteral("text|get_report")) == 1);
    }
    pm.request_text(QStringLiteral("no-such"), QStringLiteral("get_report"));
    check("text for unknown plugin still answered with ERROR",
          spin_until([&] {
              for (const QString& t : texts)
                  if (t.startsWith(QStringLiteral("no-such|")) &&
                      t.contains(QStringLiteral("ERROR:")))
                      return true;
              return false;
          }, 10000));

    // 面板文本请求有界:同插件连发 5 条只投递 1 条,其余静默丢弃
    {
        const int before = texts.count(
            QStringLiteral("panel-c|get_report|hello-text"));
        for (int i = 0; i < 5; ++i)
            pm.request_text(QStringLiteral("panel-c"),
                            QStringLiteral("get_report"));
        spin_for(1000);
        check("panel text requests bounded to one in flight",
              texts.count(QStringLiteral("panel-c|get_report|hello-text")) ==
                  before + 1);
    }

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
    check("render refused without actual graphics (panel-b/panel-d)",
          pm.request_render_async(QStringLiteral("panel-b"), 64, 64, &app,
                                  [](quint64, bool, const QImage&) {}) == 0 &&
              pm.request_render_async(
                  QStringLiteral("panel-d"), 64, 64, &app,
                  [](quint64, bool, const QImage&) {}) == 0);
    {   // 渲染响应尺寸校验:host 回 512x512 而请求 32x32(超 2 倍容忍) →
        // 单帧失败 + 计数 +1,插件不 disable,后续请求照常(小于请求尺寸也收)
        bool bomb_done = false;
        bool bomb_ok = true;
        pm.request_render_async(QStringLiteral("panel-e"), 32, 32, &app,
                                [&](quint64, bool ok, const QImage&) {
                                    bomb_done = true;
                                    bomb_ok = ok;
                                });
        const bool answered = spin_until([&] { return bomb_done; }, 10000);
        check("oversize render reply dropped (bomb guard)",
              answered && !bomb_ok && pm.render_oversize_count() == 1);
        bool again_ok = false;
        pm.request_render_async(QStringLiteral("panel-e"), 1024, 1024, &app,
                                [&](quint64, bool ok, const QImage& img) {
                                    again_ok = ok && img.size() == QSize(512, 512);
                                });
        check("plugin still serves render after dropped frame",
              spin_until([&] { return again_ok; }, 10000) &&
                  pm.render_oversize_count() == 1);
    }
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

    // load_all 目录并集:只传空目录(模拟市场重载)不丢原开发目录,
    // restart_all 仍按并集重扫到原插件
    {
        const QString empty_dir = tmp.path() + QStringLiteral("/empty");
        QDir().mkpath(empty_dir);
        pm.load_all(empty_dir);
        const PluginRestartAllResult rr = pm.restart_all();
        check("load_all union keeps dev dir for restart_all",
              rr.attempted >= 3 && rr.ok >= 3 &&
                  spin_until(
                      [&] {
                          return pm.is_plugin_protocol(
                              QStringLiteral("PANEL_A"));
                      },
                      20000));
    }

    // ---- 第二阶段:真实 host + JS 夹具(reset/超限响应/reset 失败禁用)----
    pm.stop_all();
    spin_for(500);  // fake host 进程退出,释放 bplc-plugin-host 文件
    const QString real_host =
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/real-bplc-plugin-host");
    check("real bplc-plugin-host beside probe exe", QFile::exists(real_host));
    QFile::remove(host);
    check("real host installed as bplc-plugin-host",
          QFile::copy(real_host, host));
    QFile(host).setPermissions(QFile(host).permissions() |
                               QFileDevice::ExeOwner);

    const QString plugins2 = tmp.path() + QStringLiteral("/plugins2");
    const QString js_dir = plugins2 + QStringLiteral("/js-reset");
    const QString broken_js_dir = plugins2 + QStringLiteral("/js-broken");
    const QString lua_dir = plugins2 + QStringLiteral("/lua-noise");
    QDir().mkpath(js_dir);
    QDir().mkpath(broken_js_dir);
    QDir().mkpath(lua_dir);
    // 顶层 let/const/class:同一引擎重复 evaluate 会报重复声明,
    // reset 重初始化必须换新引擎;counter 验证状态随 reset 清零。
    const QByteArray js_script = R"JS(
let counter = 0;
const LIMIT = 100;
class Box { constructor() { this.v = LIMIT; } }
let box = new Box();
// 未声明全局变量累计:引擎复用时 reset 后仍残留(init 变 2),换新引擎才清零
init_count = (typeof init_count === "undefined" ? 0 : init_count) + 1;
function get_info() { return {protocolId: "JS_RESET", displayName: "JS Reset"}; }
function parse(frame) {
    counter += 1;
    return {accept: true, summary: "js-reset counter=" + counter + " box=" + box.v};
}
function get_report() { return "counter=" + counter + " init=" + init_count; }
function get_big_report() { return "界".repeat(800000); }
)JS";
    const QByteArray broken_script = R"JS(
let counter = 0;
const LIMIT = 7;
function get_info() { return {protocolId: "JS_BROKEN", displayName: "JS Broken"}; }
function parse(frame) { counter += 1; return {accept: true, summary: "broken " + counter}; }
function get_report() { return "counter=" + counter; }
)JS";
    check("js-reset fixture",
          write_file(js_dir + QStringLiteral("/plugin.json"),
              R"({"api_version":1,"name":"js-reset","protocol_id":"JS_RESET","display_name":"JS Reset","entry":"parser.js","runtime":"js","version":"1.0.0","has_parser":true,"provides_windows":true,"panel":"report","panel_function":"get_report"})") &&
          write_file(js_dir + QStringLiteral("/parser.js"), js_script));
    // 噪声渲染走 Lua:逐像素 fill_rect 在 JS 里慢到逼近看门狗,
    // Lua 循环快得多;调色板颜色伪随机映射到全 24 位,相邻像素
    // 颜色无结构,PNG 压不下去,1024x1024 噪声图必超帧上限。
    const QByteArray lua_script = R"LUA(
local palette = {}
for i = 0, 65535 do
    palette[i] = string.format("#%06x", ((i + 1) * 2654435761 >> 8) & 0xffffff)
end
function get_info() return {protocolId = "LUA_NOISE", displayName = "Lua Noise"} end
function parse(frame) return {accept = false, rejectReason = "graphics only"} end
function render(p, w, h)
    if w < 200 then p.clear("#ffffff"); p.fill_rect(0, 0, w, h, "#336699"); return end
    local fill = p.fill_rect
    for y = 0, h - 1 do
        local row = y * 65599
        for x = 0, w - 1 do
            fill(x, y, 1, 1, palette[((x * 40503) ~ row) & 65535])
        end
    end
end
)LUA";
    check("lua-noise fixture",
          write_file(lua_dir + QStringLiteral("/plugin.json"),
              R"({"api_version":1,"name":"lua-noise","protocol_id":"LUA_NOISE","display_name":"Lua Noise","entry":"parser.lua","runtime":"lua","version":"1.0.0","has_parser":true,"provides_windows":true,"graphics":true})") &&
          write_file(lua_dir + QStringLiteral("/parser.lua"), lua_script));
    check("js-broken fixture",
          write_file(broken_js_dir + QStringLiteral("/plugin.json"),
              R"({"api_version":1,"name":"js-broken","protocol_id":"JS_BROKEN","display_name":"JS Broken","entry":"parser.js","runtime":"js","version":"1.0.0","has_parser":true,"provides_windows":true,"panel":"report","panel_function":"get_report"})") &&
          write_file(broken_js_dir + QStringLiteral("/parser.js"),
                     broken_script));

    QStringList statuses;
    QObject::connect(&pm, &PluginManager::plugin_status_changed,
                     [&](const QString& pid, const QString& status) {
                         statuses << pid + QLatin1Char('|') + status;
                     });
    const int rounds_before_real_host = load_rounds;
    pm.load_all(plugins2);
    check("real-host load_finished",
          spin_until([&] { return load_rounds > rounds_before_real_host; }, 20000));
    check("js-reset loaded ok via real host",
          loaded.value(QStringLiteral("js-reset")).ok &&
              pm.is_plugin_protocol(QStringLiteral("JS_RESET")));
    check("lua-noise loaded ok via real host",
          loaded.value(QStringLiteral("lua-noise")).ok &&
              pm.is_plugin_protocol(QStringLiteral("LUA_NOISE")));
    check("js-broken loaded ok via real host",
          loaded.value(QStringLiteral("js-broken")).ok &&
              pm.is_plugin_protocol(QStringLiteral("JS_BROKEN")));

    ParseResult pr;
    check("js-reset parse answered",
          parse_once(QStringLiteral("JS_RESET"), &pr) && pr.accept &&
              pr.msdu.summary.contains(QStringLiteral("counter=1")));
    texts.clear();
    pm.request_text(QStringLiteral("js-reset"), QStringLiteral("get_report"));
    check("js-reset report counter=1 init=1",
          spin_until([&] {
              return texts.contains(
                  QStringLiteral("js-reset|get_report|counter=1 init=1"));
          }, 10000));

    // 文本超帧上限:截断带标记回包,不断连不禁用,后续 parse 照常
    QString big_text;
    QObject::connect(&pm, &PluginManager::text_ready,
                     [&](const QString& pid, const QString& func,
                         const QString& text) {
                         if (pid == QStringLiteral("js-reset") &&
                             func == QStringLiteral("get_big_report"))
                             big_text = text;
                     });
    pm.request_text(QStringLiteral("js-reset"),
                    QStringLiteral("get_big_report"));
    check("oversize text truncated with marker, not disconnected",
          spin_until([&] { return !big_text.isEmpty(); }, 10000) &&
              big_text.contains(QStringLiteral("[truncated:")) &&
              big_text.startsWith(QStringLiteral("界")) &&
              big_text.toUtf8().size() <= 1024 * 1024 &&
              pm.is_plugin_protocol(QStringLiteral("JS_RESET")));
    check("js-reset parse still answered after oversize text",
          parse_once(QStringLiteral("JS_RESET"), &pr) && pr.accept &&
              pr.msdu.summary.contains(QStringLiteral("counter=2")));

    // 渲染 PNG 超帧上限:失败回包(不超时、不禁用),小图渲染照常
    bool render_done = false;
    bool render_ok2 = true;
    QElapsedTimer render_timer;
    render_timer.start();
    pm.request_render_async(QStringLiteral("lua-noise"), 1024, 1024, &app,
                            [&](quint64, bool ok, const QImage&) {
                                render_done = true;
                                render_ok2 = ok;
                            });
    const bool render_answered =
        spin_until([&] { return render_done; }, 10000);
    std::printf("oversize render answered=%d ok=%d elapsed=%lld ms\n",
                render_answered ? 1 : 0, render_ok2 ? 1 : 0,
                static_cast<long long>(render_timer.elapsed()));
    check("oversize render replies failure promptly, plugin stays",
          render_answered && !render_ok2 &&
              render_timer.elapsed() < 4500 &&
              pm.is_plugin_protocol(QStringLiteral("LUA_NOISE")));
    bool small_done = false;
    bool small_ok = false;
    QSize small_size;
    pm.request_render_async(QStringLiteral("lua-noise"), 64, 64, &app,
                            [&](quint64, bool ok, const QImage& img) {
                                small_done = true;
                                small_ok = ok;
                                small_size = img.size();
                            });
    check("small render still works after oversize render",
          spin_until([&] { return small_done; }, 10000) && small_ok &&
              small_size == QSize(64, 64));

    // PanelReset:let/const/class 脚本可再初始化,累计状态清零
    // (PanelReset 与随后的 TextRequest 同 socket FIFO,顺序确定)
    pm.reset_all();
    texts.clear();
    pm.request_text(QStringLiteral("js-reset"), QStringLiteral("get_report"));
    check("js let/const/class script re-initializes after PanelReset",
          spin_until([&] {
              return texts.contains(
                  QStringLiteral("js-reset|get_report|counter=0 init=1"));
          }, 10000) &&
              pm.is_plugin_protocol(QStringLiteral("JS_RESET")));
    check("js-reset parse after PanelReset counts from zero",
          parse_once(QStringLiteral("JS_RESET"), &pr) && pr.accept &&
              pr.msdu.summary.contains(QStringLiteral("counter=1")));

    // reset 重初始化失败:脚本文件被换坏后 reset,插件须被禁用且
    // 状态信号可见(既有禁用通道),不再每帧静默 reject
    check("break js-broken script on disk",
          write_file(broken_js_dir + QStringLiteral("/parser.js"),
                     QByteArrayLiteral("throw new Error('broken after "
                                       "reset');\n")));
    statuses.clear();
    pm.reset_all();
    check("panel reset re-init failure disables plugin visibly",
          spin_until([&] {
              for (const QString& s : statuses)
                  if (s.startsWith(QStringLiteral("js-broken|disabled: ")))
                      return true;
              return false;
          }, 10000) &&
              !pm.is_plugin_protocol(QStringLiteral("JS_BROKEN")) &&
              pm.plugin_not_loaded(QStringLiteral("js-broken")));
    check("broken plugin no longer parses (not silent reject loop)",
          !parse_once(QStringLiteral("JS_BROKEN"), &pr));
    check("healthy plugin unaffected by sibling reset failure",
          spin_until([&] {
              return pm.is_plugin_protocol(QStringLiteral("JS_RESET"));
          }, 10000) &&
              parse_once(QStringLiteral("JS_RESET"), &pr) && pr.accept);

    pm.stop_all();
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    app.exec();
    QFile::remove(host);
    std::printf("\nRESULT: %s (%d failures)\n",
                g_fails ? "FAILURES" : "ALL PASS", g_fails);
    return g_fails ? 1 : 0;
}
