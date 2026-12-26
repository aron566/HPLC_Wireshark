/// @file plugin_identity_probe.cpp
/// @brief 1B+回归:脚本解析器自带窗口告警 + protocol_id 可选/身份键=name
///
/// @details plugin.json 不再必填 protocol_id。纯分析/面板插件以
///          manifest.name 独立身份加载、只订阅 feed,不注册解析器、
///          不进下拉框;manager 以 name 为身份键(m_plugins/
///          m_known_manifests/m_not_loaded/状态信号),同 protocol_id
///          不同 name 可共存,解析器注册归属仍唯一(先到先得),
///          parse 按 protocol_id 落到注册归属者。旧清单(带
///          protocol_id)恒接受;has_parser 无 protocol_id 无从注册,
///          清单无效。身份类 API 以 name 寻址,旧式 protocol_id 入参
///          回退解析(保现有探针语义)。
///          js/lua 解析器须声明 provides_windows 自带界面/字段树/
///          hex(宿主字段树不渲染脚本 fields);加载时未声明明确
///          qWarning 告警,native 与已声明者不告警。
///          探针机制:自复制为 bplc-plugin-host 的 fake host,按清单
///          声明发 Hello;feed/parse 到达落盘供断言。
///          归属失效:同 protocol_id 两插件中归属者停用后,旧代理
///          (含导出重剖探针模式)、直调与精确 parse、激活通知一律
///          失败,is_plugin_protocol 不被未注册的同协议插件骗过,
///          parse 不落到它头上。
///          旧代码跑本探针:无 protocol_id 清单无效、纯分析不加载;
///          同 protocol_id 两插件扫描去重只剩一个;脚本解析器无告警;
///          归属失效后 parse 回退落到未注册的同协议插件。
///          预期输出 `RESULT: ALL PASS (0 failures)`,exit 0。
///          必须以 ASan+UBSan 构建运行(build.sh 已加)。

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <cstdio>

#include "plugin_manager.h"
#include "plugin_parser_proxy.h"
#include "plugin_ipc.h"
#include "../fake_host_proto.h"
#include "protocolfactory.h"

namespace {

int g_checks = 0;
int g_fails = 0;
QStringList g_warnings;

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

/// @brief fake-host 模式:按清单声明发 Hello,feed/parse 落盘,parse 回 accept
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
            if (mt == plugin_ipc::MsgType::Ping) {
                send(plugin_ipc::MsgType::Pong, fake_host::make_pong(payload));
            } else if (mt == plugin_ipc::MsgType::HelloAck) {
                bool ok = false;
                QString reason, reg_id;
                fake_host::parse_hello_ack(payload, &ok, &reason, &reg_id);
                write_file(dir + QStringLiteral("/helloack.txt"),
                           reg_id.toUtf8());
                append_file(dir + QStringLiteral("/acks.txt"),
                            QByteArrayLiteral("ack\n"));
            } else if (mt == plugin_ipc::MsgType::MsduInfoFeed) {
                append_file(dir + QStringLiteral("/feed.txt"),
                            QByteArrayLiteral("feed\n"));
            } else if (mt == plugin_ipc::MsgType::ParseRequest) {
                append_file(dir + QStringLiteral("/parse.txt"),
                            QByteArrayLiteral("parse\n"));
                fake_host::pb::ParseRequest req;
                quint64 seq = 0;
                if (plugin_ipc::parse_message(payload, &req)) seq = req.seq();
                fake_host::pb::ParseResponse resp;
                resp.set_seq(seq);
                resp.set_ok(true);
                resp.mutable_result()->set_accept(true);
                resp.mutable_result()->mutable_msdu()->set_present(true);
                resp.mutable_result()->mutable_msdu()->set_summary(
                    m.value(QStringLiteral("name")).toString().toStdString());
                send(plugin_ipc::MsgType::ParseResponse,
                     plugin_ipc::serialize_message(resp));
            } else if (mt == plugin_ipc::MsgType::Shutdown) {
                app.quit();
            }
        }
    });
    s.connectToServer(a.at(si + 1));
    if (!s.waitForConnected(10000)) return 2;
    quint32 caps = 0;
    if (m.value(QStringLiteral("has_parser")).toBool())
        caps |= plugin_ipc::kCapabilityHasParser;
    if (m.value(QStringLiteral("subscribe_msdu_info")).toBool())
        caps |= plugin_ipc::kCapabilitySubscribeMsduInfo;
    if (m.value(QStringLiteral("provides_windows")).toBool())
        caps |= plugin_ipc::kCapabilityProvidesWindows;
    send(plugin_ipc::MsgType::Hello,
         fake_host::make_hello(
             m.value(QStringLiteral("name")).toString(),
             m.value(QStringLiteral("protocol_id")).toString(), caps));
    return app.exec();
}

bool make_fixture(const QString& dir, const QByteArray& manifest,
                  const QString& entry) {
    QDir().mkpath(dir);
    return write_file(dir + QStringLiteral("/plugin.json"), manifest) &&
           write_file(dir + QLatin1Char('/') + entry,
                      QByteArrayLiteral("-- identity probe stub\n"));
}

bool warning_contains(const QString& a, const QString& b = QString()) {
    for (const QString& w : g_warnings)
        if (w.contains(a) && (b.isEmpty() || w.contains(b))) return true;
    return false;
}

bool warning_about(const QString& name) {
    for (const QString& w : g_warnings)
        if (w.contains(name) && w.contains(QStringLiteral("provides_windows")))
            return true;
    return false;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i)
        if (qstrcmp(argv[i], "--socket") == 0) return fake_host_main(argc, argv);

    QApplication app(argc, argv);
    qInstallMessageHandler([](QtMsgType type, const QMessageLogContext&,
                              const QString& msg) {
        if (type == QtWarningMsg) g_warnings.append(msg);
        std::fprintf(stderr, "%s\n", qPrintable(msg));
    });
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
    const QString analysis_dir = plugins + QStringLiteral("/id-analysis");
    const QString shared_a_dir = plugins + QStringLiteral("/id-shared-a");
    const QString shared_b_dir = plugins + QStringLiteral("/id-shared-b");
    const QString nowin_dir = plugins + QStringLiteral("/id-script-nowin");
    const QString win_dir = plugins + QStringLiteral("/id-script-win");
    const QString native_dir = plugins + QStringLiteral("/id-native-nowin");

    // 纯分析:无 protocol_id,只订阅 feed
    check("analysis fixture written", make_fixture(analysis_dir,
          R"({"api_version":1,"name":"id-analysis","display_name":"纯分析","display_name_en":"Analysis","entry":"analysis.js","runtime":"js","version":"1.0.0","subscribe_msdu_info":true})",
          QStringLiteral("analysis.js")));
    // 同 protocol_id 不同 name:两者都声明 has_parser+provides_windows
    check("shared-a fixture written", make_fixture(shared_a_dir,
          R"({"api_version":1,"name":"id-shared-a","protocol_id":"SHARED_2024","display_name":"共享 A","display_name_en":"Shared A","entry":"parser.lua","runtime":"lua","version":"1.0.0","has_parser":true,"provides_windows":true})",
          QStringLiteral("parser.lua")));
    check("shared-b fixture written", make_fixture(shared_b_dir,
          R"({"api_version":1,"name":"id-shared-b","protocol_id":"SHARED_2024","display_name":"共享 B","display_name_en":"Shared B","entry":"parser.lua","runtime":"lua","version":"1.0.0","has_parser":true,"provides_windows":true})",
          QStringLiteral("parser.lua")));
    // 脚本解析器未声明 provides_windows
    check("script-nowin fixture written", make_fixture(nowin_dir,
          R"({"api_version":1,"name":"id-script-nowin","protocol_id":"NOWIN_2024","display_name":"无窗脚本","display_name_en":"NoWin","entry":"parser.js","runtime":"js","version":"1.0.0","has_parser":true})",
          QStringLiteral("parser.js")));
    check("script-win fixture written", make_fixture(win_dir,
          R"({"api_version":1,"name":"id-script-win","protocol_id":"WIN_2024","display_name":"有窗脚本","display_name_en":"Win","entry":"parser.lua","runtime":"lua","version":"1.0.0","has_parser":true,"provides_windows":true})",
          QStringLiteral("parser.lua")));
    // native 解析器未声明 provides_windows:走宿主渲染,不告警
    check("native-nowin fixture written", make_fixture(native_dir,
          R"({"api_version":1,"name":"id-native-nowin","protocol_id":"NATWIN_2024","display_name":"Native 无窗","display_name_en":"Native","entry":"libnatwin.so","runtime":"native","version":"1.0.0","has_parser":true})",
          QStringLiteral("libnatwin.so")));

    // --- 清单层:无 protocol_id 接受 / has_parser 无 protocol_id 拒绝 ---
    {
        const PluginManifest m = read_plugin_manifest(analysis_dir);
        check("manifest: no protocol_id accepted (pure analysis)",
              m.valid && m.protocol_id.isEmpty() &&
                  m.name == QStringLiteral("id-analysis"));
        const QString bad_dir = tmp.path() + QStringLiteral("/bad-parser");
        make_fixture(bad_dir,
            R"({"api_version":1,"name":"bad-parser","display_name":"坏","entry":"parser.js","runtime":"js","version":"1.0.0","has_parser":true})",
            QStringLiteral("parser.js"));
        const PluginManifest bad = read_plugin_manifest(bad_dir);
        check("manifest: has_parser without protocol_id rejected",
              !bad.valid && bad.error.contains(QStringLiteral("protocol_id")));
        const PluginManifest old = read_plugin_manifest(shared_a_dir);
        check("manifest: legacy manifest with protocol_id accepted",
              old.valid &&
                  old.protocol_id == QStringLiteral("SHARED_2024"));
        check("predicate: script parser without windows warns",
              plugin_script_parser_needs_windows_warning(
                  read_plugin_manifest(nowin_dir)) &&
                  !plugin_script_parser_needs_windows_warning(
                      read_plugin_manifest(win_dir)) &&
                  !plugin_script_parser_needs_windows_warning(
                      read_plugin_manifest(native_dir)) &&
                  !plugin_script_parser_needs_windows_warning(m));
    }

    auto& pm = PluginManager::instance();
    QHash<QString, QStringList> status;
    QObject::connect(&pm, &PluginManager::plugin_status_changed,
                     [&](const QString& id, const QString& st) {
                         status[id] << st;
                     });
    pm.load_all(plugins);

    // 告警在加载时发出(start_plugin 同步 qWarning)
    check("script parser without provides_windows warned at load",
          warning_about(QStringLiteral("id-script-nowin")));
    check("script parser with provides_windows not warned",
          !warning_about(QStringLiteral("id-script-win")));
    check("native parser without provides_windows not warned",
          !warning_about(QStringLiteral("id-native-nowin")));

    // 六者都 ready(状态信号以 name 为键)
    const QStringList names = {QStringLiteral("id-analysis"),
                               QStringLiteral("id-shared-a"),
                               QStringLiteral("id-shared-b"),
                               QStringLiteral("id-script-nowin"),
                               QStringLiteral("id-script-win"),
                               QStringLiteral("id-native-nowin")};
    check("all six plugins ready (status keyed by name)",
          spin_until([&] {
              for (const QString& n : names)
                  if (!status.value(n).contains(QStringLiteral("ready")))
                      return false;
              return true;
          }, 20000));
    check("HelloAck files written",
          spin_until([&] {
              return QFile::exists(analysis_dir +
                                   QStringLiteral("/helloack.txt")) &&
                     QFile::exists(shared_a_dir +
                                   QStringLiteral("/helloack.txt")) &&
                     QFile::exists(shared_b_dir +
                                   QStringLiteral("/helloack.txt"));
          }, 10000));

    // --- 纯分析:以 name 加载、收 feed、不注册、不进下拉框 ---
    check("analysis: in plugin_names, not a plugin protocol",
          pm.plugin_names().contains(QStringLiteral("id-analysis")) &&
              !pm.is_plugin_protocol(QString()) &&
              !pm.plugin_protocol_ids().contains(QString()));
    check("analysis: capabilities by name = subscribe only",
          pm.plugin_capabilities(QStringLiteral("id-analysis")) ==
              plugin_ipc::kCapabilitySubscribeMsduInfo);
    check("analysis: display/needs_restart/not_loaded by name",
          pm.plugin_display_name(QStringLiteral("id-analysis")) ==
                  QStringLiteral("纯分析") &&
              !pm.plugin_needs_restart(QStringLiteral("id-analysis")) &&
              !pm.plugin_not_loaded(QStringLiteral("id-analysis")));
    check("analysis: not registered, HelloAck registration id empty",
          read_file(analysis_dir + QStringLiteral("/helloack.txt"))
                  .isEmpty() &&
              protocol_owner_plugin_id(QString()).isEmpty());
    {
        ParseResult r;
        r.accept = true;
        r.msdu.present = true;
        r.msdu.summary = QStringLiteral("identity-feed");
        BplcFrame frame;
        pm.broadcast_msdu_feed(r, frame);
    }
    check("analysis: receives MsduInfo feed",
          spin_until([&] {
              return read_file(analysis_dir + QStringLiteral("/feed.txt"))
                         .contains(QStringLiteral("feed"));
          }, 10000));
    spin_for(300);
    check("analysis: non-subscribers receive no feed",
          !QFile::exists(shared_a_dir + QStringLiteral("/feed.txt")) &&
              !QFile::exists(shared_b_dir + QStringLiteral("/feed.txt")));

    // --- 同 protocol_id 两 name 共存,注册归属唯一 ---
    const QString owner =
        protocol_owner_plugin_id(QStringLiteral("SHARED_2024"));
    check("shared: both coexist in plugin_names",
          pm.plugin_names().contains(QStringLiteral("id-shared-a")) &&
              pm.plugin_names().contains(QStringLiteral("id-shared-b")));
    check("shared: protocol id listed once",
          pm.plugin_protocol_ids().count(QStringLiteral("SHARED_2024")) ==
              1);
    check("shared: exactly one registration owner (a or b)",
          owner == QStringLiteral("id-shared-a") ||
              owner == QStringLiteral("id-shared-b"));
    const QString loser = owner == QStringLiteral("id-shared-a")
                              ? QStringLiteral("id-shared-b")
                              : QStringLiteral("id-shared-a");
    const QString owner_dir =
        owner == QStringLiteral("id-shared-a") ? shared_a_dir : shared_b_dir;
    const QString loser_dir =
        owner == QStringLiteral("id-shared-a") ? shared_b_dir : shared_a_dir;
    check("shared: owner HelloAck has id, loser empty but ready",
          read_file(owner_dir + QStringLiteral("/helloack.txt")) == owner &&
              read_file(loser_dir + QStringLiteral("/helloack.txt"))
                  .isEmpty() &&
              status.value(loser).contains(QStringLiteral("ready")));
    check("shared: display/capabilities distinct by name",
          pm.plugin_display_name(QStringLiteral("id-shared-a")) ==
                  QStringLiteral("共享 A") &&
              pm.plugin_display_name(QStringLiteral("id-shared-b")) ==
                  QStringLiteral("共享 B") &&
              (pm.plugin_capabilities(QStringLiteral("id-shared-a")) &
               plugin_ipc::kCapabilityHasParser) &&
              (pm.plugin_capabilities(QStringLiteral("id-shared-b")) &
               plugin_ipc::kCapabilityHasParser));
    check("shared: is_plugin_protocol by protocol_id still resolves",
          pm.is_plugin_protocol(QStringLiteral("SHARED_2024")));
    // D3:同 protocol_id 多候选时旧式身份寻址一律拒绝,不撕错插件
    check("shared: ambiguous legacy addressing refused (caps/display)",
          pm.plugin_capabilities(QStringLiteral("SHARED_2024")) == 0 &&
              pm.plugin_display_name(QStringLiteral("SHARED_2024")) ==
                  QStringLiteral("SHARED_2024") &&
              !pm.has_graphics(QStringLiteral("SHARED_2024")) &&
              warning_contains(QStringLiteral("ambiguous"),
                               QStringLiteral("SHARED_2024")));
    {
        const int a_ready = status.value(QStringLiteral("id-shared-a"))
                                .count(QStringLiteral("ready"));
        const int b_ready = status.value(QStringLiteral("id-shared-b"))
                                .count(QStringLiteral("ready"));
        check("shared: ambiguous legacy restart refused, neither restarted",
              !pm.restart_plugin(QStringLiteral("SHARED_2024")));
        spin_for(500);
        check("shared: both still ready after refused restart",
              status.value(QStringLiteral("id-shared-a"))
                      .count(QStringLiteral("ready")) == a_ready &&
                  status.value(QStringLiteral("id-shared-b"))
                          .count(QStringLiteral("ready")) == b_ready &&
                  pm.plugin_names().contains(
                      QStringLiteral("id-shared-a")) &&
                  pm.plugin_names().contains(
                      QStringLiteral("id-shared-b")));
    }
    // D3:候选唯一的旧式 protocol_id 寻址仍可用,但告警提示改传 name
    check("legacy: unique protocol_id addressing resolves with warning",
          (pm.plugin_capabilities(QStringLiteral("NOWIN_2024")) &
           plugin_ipc::kCapabilityHasParser) &&
              pm.plugin_display_name(QStringLiteral("NOWIN_2024")) ==
                  QStringLiteral("无窗脚本") &&
              warning_contains(QStringLiteral("legacy protocol_id"),
                               QStringLiteral("NOWIN_2024")));
    {
        // parse 按 protocol_id 落到注册归属者,不落到未注册的同协议插件
        BplcFrame frame;
        MsduState msdu;
        ParseResult r;
        const bool ok = pm.parse_via_plugin(
            QStringLiteral("SHARED_2024"), frame, msdu, ParseFilter{}, &r);
        check("shared: parse_via_plugin routed to registration owner",
              ok && r.accept && r.msdu.summary == owner &&
                  QFile::exists(owner_dir + QStringLiteral("/parse.txt")) &&
                  !QFile::exists(loser_dir + QStringLiteral("/parse.txt")));
    }

    // --- 按 name 重启纯分析与 shared loser,不影响他人 ---
    check("restart analysis by name returns true",
          pm.restart_plugin(QStringLiteral("id-analysis")));
    check("analysis ready again after restart",
          spin_until([&] {
              return status.value(QStringLiteral("id-analysis"))
                         .count(QStringLiteral("ready")) >= 2;
          }, 20000));
    {
        ParseResult r;
        r.accept = true;
        r.msdu.present = true;
        BplcFrame frame;
        pm.broadcast_msdu_feed(r, frame);
    }
    check("analysis receives feed after restart",
          spin_until([&] {
              return read_file(analysis_dir + QStringLiteral("/feed.txt"))
                         .count(QStringLiteral("feed")) >= 2;
          }, 10000));
    check("restart shared loser by name returns true",
          pm.restart_plugin(loser));
    check("loser ready again, owner registration intact",
          spin_until([&] {
              return status.value(loser).count(QStringLiteral("ready")) >=
                     2;
          }, 20000) &&
              protocol_owner_plugin_id(QStringLiteral("SHARED_2024")) ==
                  owner &&
              pm.is_plugin_protocol(QStringLiteral("SHARED_2024")));

    // --- 归属失效:旧代理/直调/精确 parse 不得落到未注册的同协议插件 ---
    {
        // 归属仍在时经注册表工厂建旧代理(与下拉框选择/导出重剖同路),
        // 并确认它绑定归属、parse 落到归属者
        ProtocolProviderPtr prov = find_protocol_for_owner(
            QStringLiteral("SHARED_2024"), owner);
        std::unique_ptr<IProtocolParser> old_proxy =
            prov ? prov->create_parser() : nullptr;
        auto* proxy = dynamic_cast<PluginParserProxy*>(old_proxy.get());
        check("owner-loss setup: registry proxy bound to owner",
              proxy && proxy->registration_id() == owner);
        const int owner_parses_before =
            read_file(owner_dir + QStringLiteral("/parse.txt"))
                .count(QStringLiteral("parse"));
        {
            BplcFrame frame;
            MsduState msdu;
            const ParseResult r =
                old_proxy ? old_proxy->parse(frame, msdu, ParseFilter{})
                          : ParseResult{};
            check("owner-loss setup: bound proxy parses via owner",
                  r.accept && r.msdu.summary == owner);
        }
        // 导出重剖同款探针模式:归属失效后同样不得被顶替出结果
        if (old_proxy) old_proxy->set_probe_mode(true);

        // 停用归属者(meta.json 禁用 + 重扫),loser 保持 ready
        check("owner-loss setup: owner disabled in meta.json",
              write_file(owner_dir + QStringLiteral("/meta.json"),
                         QByteArrayLiteral("{\"enabled\": false}\n")));
        pm.load_all(plugins);
        check("owner-loss: owner gone, registration drained, loser ready",
              spin_until(
                  [&] {
                      return protocol_owner_plugin_id(
                                 QStringLiteral("SHARED_2024"))
                                 .isEmpty() &&
                             !pm.plugin_names().contains(owner) &&
                             pm.plugin_names().contains(loser);
                  },
                  20000));
        check("owner-loss: is_plugin_protocol not fooled by loser",
              !pm.is_plugin_protocol(QStringLiteral("SHARED_2024")) &&
                  !pm.is_plugin_protocol(QStringLiteral("SHARED_2024"),
                                         owner) &&
                  !pm.is_plugin_protocol(QStringLiteral("SHARED_2024"),
                                         loser));
        {
            BplcFrame frame;
            MsduState msdu;
            const ParseResult r =
                old_proxy ? old_proxy->parse(frame, msdu, ParseFilter{})
                          : ParseResult{};
            check("owner-loss: old proxy parse fails, not via loser",
                  !r.accept &&
                      r.reject_reason ==
                          QLatin1String(kPluginUnavailableReason) &&
                      !QFile::exists(loser_dir +
                                     QStringLiteral("/parse.txt")) &&
                      read_file(owner_dir + QStringLiteral("/parse.txt"))
                              .count(QStringLiteral("parse")) ==
                          owner_parses_before + 1);
        }
        {
            BplcFrame frame;
            MsduState msdu;
            ParseResult r;
            check("owner-loss: direct parse fails without owner",
                  !pm.parse_via_plugin(QStringLiteral("SHARED_2024"),
                                       frame, msdu, ParseFilter{}, &r) &&
                      !QFile::exists(loser_dir +
                                     QStringLiteral("/parse.txt")));
            check("owner-loss: exact parse for loser/owner/empty fails",
                  !pm.parse_via_plugin(QStringLiteral("SHARED_2024"), loser,
                                       frame, msdu, ParseFilter{}, &r) &&
                      !pm.parse_via_plugin(QStringLiteral("SHARED_2024"),
                                           owner, frame, msdu,
                                           ParseFilter{}, &r) &&
                      !pm.parse_via_plugin(QStringLiteral("SHARED_2024"),
                                           QString(), frame, msdu,
                                           ParseFilter{}, &r) &&
                      !QFile::exists(loser_dir +
                                     QStringLiteral("/parse.txt")));
        }
        check("owner-loss: no new proxy for shared protocol or loser",
              make_plugin_parser(QStringLiteral("SHARED_2024")) == nullptr &&
                  make_plugin_parser(QStringLiteral("SHARED_2024"), loser) ==
                      nullptr &&
                  make_plugin_parser(QStringLiteral("SHARED_2024"), owner) ==
                      nullptr);
        check("owner-loss: activation notify refused for all bindings",
              !pm.notify_parser_activated(QStringLiteral("SHARED_2024"),
                                          owner, true) &&
                  !pm.notify_parser_activated(QStringLiteral("SHARED_2024"),
                                              loser, true) &&
                  !pm.notify_parser_activated(QStringLiteral("SHARED_2024"),
                                              QString(), true));
        check("owner-loss: loser itself still ready by name",
              pm.plugin_names().contains(loser) &&
                  (pm.plugin_capabilities(loser) &
                   plugin_ipc::kCapabilityHasParser) &&
                  status.value(loser).contains(QStringLiteral("ready")));
    }

    // --- D4:同 name 冲突告警(同根重名先到先得 / 运行中新目录跳过) ---
    {
        const QString dup_root = tmp.path() + QStringLiteral("/dup-root");
        make_fixture(dup_root + QStringLiteral("/dup-a"),
            R"({"api_version":1,"name":"id-dup","display_name":"重名 A","entry":"a.js","runtime":"js","version":"1.0.0"})",
            QStringLiteral("a.js"));
        make_fixture(dup_root + QStringLiteral("/dup-b"),
            R"({"api_version":1,"name":"id-dup","display_name":"重名 B","entry":"b.js","runtime":"js","version":"1.0.0"})",
            QStringLiteral("b.js"));
        pm.load_all(dup_root);
        check("dup: same-root duplicate name warned, first kept",
              spin_until(
                  [&] {
                      return status.value(QStringLiteral("id-dup"))
                          .contains(QStringLiteral("ready"));
                  },
                  20000) &&
                  pm.plugin_display_name(QStringLiteral("id-dup")) ==
                      QStringLiteral("重名 A") &&
                  warning_contains(QStringLiteral("duplicate plugin name"),
                                   QStringLiteral("id-dup")));
        const QString conflict_root =
            tmp.path() + QStringLiteral("/conflict-root");
        make_fixture(conflict_root + QStringLiteral("/copy-analysis"),
            R"({"api_version":1,"name":"id-analysis","display_name":"冒名分析","entry":"c.js","runtime":"js","version":"9.9.9","subscribe_msdu_info":true})",
            QStringLiteral("c.js"));
        // 后扫目录为准:扫描清单指向新目录,但运行中实例不被顶替
        pm.load_all(QStringList() << plugins << conflict_root);
        spin_for(500);
        check("dup: running same-name new directory skipped with warning",
              pm.plugin_names().contains(QStringLiteral("id-analysis")) &&
                  pm.plugin_display_name(QStringLiteral("id-analysis")) ==
                      QStringLiteral("纯分析") &&
                  warning_contains(QStringLiteral("already running"),
                                   QStringLiteral("id-analysis")));
    }

    // --- D3 撞串:入参曾是某插件 name,停用后不得回退到 protocol_id
    //     与之相同的其他插件(旧实现会撕到 id-tear-y 头上) ---
    {
        const QString tear_root = tmp.path() + QStringLiteral("/tear-root");
        const QString tear_x = tear_root + QStringLiteral("/tear-x");
        make_fixture(tear_x,
            R"({"api_version":1,"name":"TEAR_2024","protocol_id":"TEAR_X_2024","display_name":"撕 X","entry":"x.js","runtime":"js","version":"1.0.0"})",
            QStringLiteral("x.js"));
        make_fixture(tear_root + QStringLiteral("/tear-y"),
            R"({"api_version":1,"name":"id-tear-y","protocol_id":"TEAR_2024","display_name":"撕 Y","entry":"y.js","runtime":"js","version":"1.0.0","subscribe_msdu_info":true})",
            QStringLiteral("y.js"));
        pm.load_all(tear_root);
        check("tear: both ready, exact name beats other's protocol_id",
              spin_until(
                  [&] {
                      return status.value(QStringLiteral("TEAR_2024"))
                                 .contains(QStringLiteral("ready")) &&
                             status.value(QStringLiteral("id-tear-y"))
                                 .contains(QStringLiteral("ready"));
                  },
                  20000) &&
                  pm.plugin_display_name(QStringLiteral("TEAR_2024")) ==
                      QStringLiteral("撕 X") &&
                  pm.plugin_capabilities(QStringLiteral("TEAR_2024")) == 0 &&
                  pm.plugin_capabilities(QStringLiteral("id-tear-y")) ==
                      plugin_ipc::kCapabilitySubscribeMsduInfo);
        // 停用 X(meta.json):name 未命中后旧实现回退到 Y
        write_file(tear_x + QStringLiteral("/meta.json"),
                   QByteArrayLiteral("{\"enabled\": false}\n"));
        pm.load_all(tear_root);
        check("tear: X stopped, Y still ready",
              spin_until(
                  [&] {
                      return !pm.plugin_names().contains(
                                 QStringLiteral("TEAR_2024")) &&
                             pm.plugin_names().contains(
                                 QStringLiteral("id-tear-y"));
                  },
                  20000));
        check("tear: stopped name does not fall back to protocol twin",
              pm.plugin_capabilities(QStringLiteral("TEAR_2024")) == 0 &&
                  pm.plugin_display_name(QStringLiteral("TEAR_2024")) ==
                      QStringLiteral("TEAR_2024") &&
                  !pm.plugin_needs_restart(QStringLiteral("TEAR_2024")) &&
                  !pm.plugin_not_loaded(QStringLiteral("TEAR_2024")));
        const int y_ready = status.value(QStringLiteral("id-tear-y"))
                                .count(QStringLiteral("ready"));
        check("tear: restart by stopped name skips (meta disabled), Y untouched",
              pm.restart_plugin(QStringLiteral("TEAR_2024")));
        spin_for(500);
        check("tear: Y not restarted by X's name",
              status.value(QStringLiteral("id-tear-y"))
                      .count(QStringLiteral("ready")) == y_ready);
        QFile::remove(tear_x + QStringLiteral("/meta.json"));
        check("tear: restart by exact name revives X only",
              pm.restart_plugin(QStringLiteral("TEAR_2024")) &&
                  spin_until(
                      [&] {
                          return status.value(QStringLiteral("TEAR_2024"))
                                     .count(QStringLiteral("ready")) >= 2;
                      },
                      20000) &&
                  status.value(QStringLiteral("id-tear-y"))
                          .count(QStringLiteral("ready")) == y_ready);
    }

    pm.stop_all();
    check("stop_all: shared registration drained",
          protocol_owner_plugin_id(QStringLiteral("SHARED_2024"))
              .isEmpty());
    QTimer::singleShot(0, &app, &QCoreApplication::quit);
    app.exec();
    QFile::remove(host);
    std::printf("\nRESULT: %s (%d failures)\n",
                g_fails ? "FAILURES" : "ALL PASS", g_fails);
    return g_fails ? 1 : 0;
}
