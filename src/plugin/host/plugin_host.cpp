/// @file plugin_host.cpp
/// @brief bplc-plugin-host 实现(多 backend)
#include "plugin_host.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QTimer>
#include <QThread>

#include <exception>

#include "plugin_backend.h"
#include "plugin_feed.h"
#include "plugin_proto_convert.h"

namespace pbmsg = ::bplc::plugin::ipc;

namespace {

/// @brief A-10:后端通知类入口的异常隔离
/// @details native 插件的回调抛 C++ 异常时若不接住,会穿过 host 事件
///          循环 std::terminate 杀掉整个 host 进程(插件被停用、帧丢失)。
///          通知类入口无回复可带错误,接住后告警即可,host 继续存活。
///          请求类入口(parse/render/图形事件)有回复帧,在各自 handler
///          内接住并以失败回复,不走本 helper。
template <typename F>
void guard_backend(const char* what, F&& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        qWarning() << "PluginHost:" << what << "threw:" << e.what();
    } catch (...) {
        qWarning() << "PluginHost:" << what << "threw unknown exception";
    }
}

/// @brief 生效解析器去重键:同一显示帧的 ParseRequest 与 PanelFrame
///        共享 arrival_us + NTB timestamp + raw_wire(外置解析器须按
///        契约回显 raw_wire;未回显则键不匹配、PanelFrame 会再剖一次,
///        属插件违约后果,见 .proto PanelFrame 注释)
QByteArray panel_frame_key(const BplcFrame& f) {
    QByteArray key;
    key.reserve(16 + f.raw_wire.size());
    const qint64 arrival = f.arrival_us;
    const quint32 ts = f.meta.timestamp;
    key.append(reinterpret_cast<const char*>(&arrival), sizeof(arrival));
    key.append(reinterpret_cast<const char*>(&ts), sizeof(ts));
    key.append(f.raw_wire);
    return key;
}

/// @brief 单条响应载荷(文本/PNG)的字节预算:帧上限减去 Envelope 与
///        proto 字段头开销的余量,保证装帧必在上限内
constexpr qint64 kResponsePayloadBudget = plugin_ipc::kMaxIpcFrame - 256;

/// @brief 文本响应超预算时截断并明示,不让整帧编码失败断连禁用插件
/// @details 按 UTF-8 字节截断且不切碎多字节序列;截断标记写明原文
///          字节数,面板上可见文本不完整,而非静默少一截。
QString truncate_text_response(const QString& text) {
    QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= kResponsePayloadBudget) return text;
    const qint64 original_size = utf8.size();
    const QByteArray marker =
        QStringLiteral("\n[truncated: plugin text of %1 bytes exceeded "
                       "the IPC frame limit]")
            .arg(original_size)
            .toUtf8();
    utf8.truncate(int(kResponsePayloadBudget - marker.size()));
    // 尾部可能切碎多字节序列:逐字节回退到合法 UTF-8 边界(至多 3 字节)
    while (!utf8.isEmpty() &&
           QString::fromUtf8(utf8).toUtf8() != utf8)
        utf8.chop(1);
    qWarning() << "PluginHost: text response truncated from"
               << original_size << "bytes to fit IPC frame";
    return QString::fromUtf8(utf8) + QString::fromUtf8(marker);
}

}  // namespace

PluginHost::PluginHost(const QString& socket_name, const QString& plugin_dir,
                       QObject* parent)
    : QObject(parent), m_socket_name(socket_name) {
    m_manifest = read_plugin_manifest(plugin_dir);
}

PluginHost::~PluginHost() {
    delete m_backend;
    m_backend = nullptr;
}

bool PluginHost::start(QString* err) {
    if (!m_manifest.valid) {
        *err = QStringLiteral("bad manifest: %1").arg(m_manifest.error);
        return false;
    }
    // api_version/min_wire_version 是插件要求的最低宿主版本:宿主 >=
    // 声明值即加载。min_app_version 由主进程 manager 把关(host 子进程
    // 不知道主程序版本,此处传空跳过该项)。
    if (const QString r =
            plugin_ipc::api_version_rejection(m_manifest.api_version);
        !r.isEmpty()) {
        *err = r;
        return false;
    }
    if (const QString r = plugin_manifest_min_rejection(
            m_manifest, QString(), plugin_ipc::kWireFormatVersion);
        !r.isEmpty()) {
        *err = r;
        return false;
    }

    m_backend = create_backend(m_manifest.runtime);
    if (!m_backend) {
        *err = QStringLiteral("unsupported runtime '%1'")
                   .arg(m_manifest.runtime);
        return false;
    }
    if (!m_backend->initialize(m_manifest, err)) {
        delete m_backend;
        m_backend = nullptr;
        return false;
    }
    apply_backend_hooks();
    // 后端协议 id 须与清单一致
    if (m_backend->protocol_id() != m_manifest.protocol_id) {
        *err = QStringLiteral("protocolId mismatch: manifest=%1 backend=%2")
                   .arg(m_manifest.protocol_id, m_backend->protocol_id());
        delete m_backend;
        m_backend = nullptr;
        return false;
    }

    // 面板统计/告警周期 flush(500 ms,同原进程内引擎节奏)
    m_flush_timer = new QTimer(this);
    connect(m_flush_timer, &QTimer::timeout,
            this, &PluginHost::flush_panel_periodic);
    m_flush_timer->start(500);

    connect(&m_socket, &QLocalSocket::connected, this, &PluginHost::on_connected);
    connect(&m_socket, &QLocalSocket::readyRead, this, &PluginHost::on_ready_read);
    connect(&m_socket, &QLocalSocket::disconnected,
            qApp, &QCoreApplication::quit);
    connect(&m_socket, &QLocalSocket::errorOccurred,
            this, &PluginHost::on_socket_error);
    m_socket.connectToServer(m_socket_name);
    if (!m_socket.waitForConnected(10000)) {
        *err = QStringLiteral("connect to main app failed: %1")
                   .arg(m_socket.errorString());
        return false;
    }
    return true;
}

int PluginHost::exec() {
    return QCoreApplication::exec();
}

void PluginHost::on_connected() {
    // 握手:api_version/min_host_wire 声明本插件要求的最低宿主版本,
    // 宿主 >= 声明值即加载(最小支持口径);能力位由清单声明。
    quint32 caps = 0;
    if (m_manifest.has_parser) caps |= plugin_ipc::kCapabilityHasParser;
    if (m_manifest.subscribe_msdu_info) caps |= plugin_ipc::kCapabilitySubscribeMsduInfo;
    if (m_manifest.provides_windows) caps |= plugin_ipc::kCapabilityProvidesWindows;
    pbmsg::Hello hello;
    hello.set_api_version(uint32_t(m_manifest.api_version));
    hello.set_name(m_manifest.name.toStdString());
    hello.set_protocol_id(m_manifest.protocol_id.toStdString());
    hello.set_wire_version(uint32_t(plugin_ipc::kWireFormatVersion));
    hello.set_capabilities(caps);
    // min_host_wire 声明清单 min_wire_version 与最小支持的较大者:
    // manager 侧 hello_version_rejection 据此再把关一次(双方版本文案)。
    hello.set_min_host_wire(uint32_t(qMax(plugin_ipc::kMinSupportedWireVersion,
                                          m_manifest.min_wire_version)));
    // 后端实际图形能力:manager 据此组装面板创建信息(声明 graphics
    // 但后端无图形时面板降级 stats)
    bool graphics = false;
    guard_backend("has_graphics",
                  [&] { graphics = m_backend && m_backend->has_graphics(); });
    hello.set_has_graphics(graphics);
    send_message(plugin_ipc::MsgType::Hello,
                 plugin_ipc::serialize_message(hello));
}

void PluginHost::on_ready_read() {
    m_rx_buf.append(m_socket.readAll());
    for (;;) {
        // 超帧上限帧流式丢弃、不断开(同 manager 侧口径)。
        if (m_rx_discard_remaining > 0) {
            const qint64 take = qMin<qint64>(m_rx_discard_remaining, m_rx_buf.size());
            m_rx_buf.remove(0, int(take));
            m_rx_discard_remaining -= take;
            if (m_rx_discard_remaining > 0) return;
            continue;
        }
        if (m_rx_buf.size() >= 4) {
            const auto* hp = reinterpret_cast<const uchar*>(m_rx_buf.constData());
            const qint64 flen = (qint64(hp[0]) << 24) | (qint64(hp[1]) << 16) |
                                (qint64(hp[2]) << 8) | qint64(hp[3]);
            if (flen > plugin_ipc::kMaxIpcFrame && flen <= 64 * 1024 * 1024) {
                m_rx_buf.remove(0, 4);
                m_rx_discard_remaining = flen;
                qWarning() << "PluginHost: dropping oversize frame" << flen;
                continue;
            }
        }
        QByteArray frame;
        const auto took = plugin_ipc::try_take_frame(m_rx_buf, frame);
        if (took == plugin_ipc::FrameTake::NeedMore) break;  // 等更多数据
        if (took == plugin_ipc::FrameTake::Bad) {
            // 帧长非法:流已失步,断开并退出(主程序会把插件标为断开)
            m_rx_buf.clear();
            m_socket.abort();
            QCoreApplication::exit(3);
            return;
        }

        quint8 t = 0;
        QByteArray payload;
        QString decode_error;
        if (!plugin_ipc::decode_frame(frame, &t, &payload, &decode_error)) {
            m_rx_buf.clear();
            m_socket.abort();
            QCoreApplication::exit(3);
            return;
        }
        handle_message(static_cast<plugin_ipc::MsgType>(t), payload);
    }
}

void PluginHost::on_disconnected() {
    QCoreApplication::quit();  // 主程序断开 → 退出
}

void PluginHost::on_socket_error(QLocalSocket::LocalSocketError e) {
    if (e != QLocalSocket::PeerClosedError)
        QCoreApplication::exit(2);
}

void PluginHost::send_message(plugin_ipc::MsgType t, const QByteArray& payload) {
    // 后端回调(总线发送/请求重绘)可能在插件自己的线程触发:socket
    // 只在 host 线程写,跨线程一律排队过来。
    if (QThread::currentThread() != thread()) {
        QMetaObject::invokeMethod(this, [this, t, payload]() {
            send_message(t, payload);
        }, Qt::QueuedConnection);
        return;
    }
    const QByteArray frame = plugin_ipc::encode_frame(static_cast<quint8>(t), payload);
    if (frame.isEmpty()) {
        // encode 失败几乎只因载荷超帧上限。通知类(总线/重绘)丢帧
        // 即可,连接保留——旧行为一律 abort,一条近上限总线消息就
        // 让插件断开被停用。文本/渲染响应已在组装时截断/改失败回包
        // 保证装得下,此处再豁免兜底:万一仍编码失败也只丢这一条
        // 响应(manager 异步请求超时以失败回调),不断连不禁用。
        // ParseResponse 丢帧会让主进程等到超时,仍 abort 快速失败。
        qWarning() << "PluginHost: failed to encode protobuf frame, type"
                   << int(t) << "payload" << payload.size() << "bytes";
        if (t == plugin_ipc::MsgType::PluginMessage ||
            t == plugin_ipc::MsgType::RequestRedraw ||
            t == plugin_ipc::MsgType::HostJumpToFrame ||
            t == plugin_ipc::MsgType::HostShowTable ||
            t == plugin_ipc::MsgType::PluginStats ||
            t == plugin_ipc::MsgType::DiagAlarms ||
            t == plugin_ipc::MsgType::TextResponse ||
            t == plugin_ipc::MsgType::RenderResponse)
            return;
        m_socket.abort();
        return;
    }
    m_socket.write(frame);
    m_socket.flush();
}

void PluginHost::apply_backend_hooks() {
    if (!m_backend) return;
    PluginHost* self = this;
    // 插件主动请求重绘 → 发 RequestRedraw 给主进程
    m_backend->set_redraw_callback([self]() {
        self->send_message(plugin_ipc::MsgType::RequestRedraw, QByteArray());
    });
    // 插件间通讯:插件发出 → PluginMessage 给主进程总线中转
    // (from 填自己的清单名;manager 侧还会按运行时清单名覆写)
    m_backend->set_bus_send_callback(
        [self](const QString& to, const QString& topic,
               const QByteArray& payload) {
            // 装帧核算先行:payload 上限 512 KiB、帧上限 1 MiB,近上限
            // payload 加头部必然超帧;本地拒绝告警,不进 encode 失败
            // 路径(更不断开连接)。
            if (!plugin_ipc::plugin_message_fits_frame(
                    self->m_manifest.name, to, topic, payload.size())) {
                qWarning() << "PluginHost: bus message to" << to << "topic"
                           << topic << "payload" << payload.size()
                           << "bytes does not fit IPC frame, dropped";
                return;
            }
            pbmsg::PluginMessage msg;
            msg.set_from(self->m_manifest.name.toStdString());
            msg.set_to(to.toStdString());
            msg.set_topic(topic.toStdString());
            msg.set_payload(payload.constData(), size_t(payload.size()));
            self->send_message(plugin_ipc::MsgType::PluginMessage,
                               plugin_ipc::serialize_message(msg));
        });
    // 主界面控制(3A:原进程内引擎回调改走 IPC):host.jumpToFrame /
    // host.showTable → 主进程 MainWindow 跳帧/弹表。回调可能在插件
    // 自己的线程触发,send_message 已做跨线程排队。
    m_backend->set_host_jump_callback([self](qint64 frame_index) {
        pbmsg::HostJumpToFrame msg;
        msg.set_frame_index(frame_index);
        self->send_message(plugin_ipc::MsgType::HostJumpToFrame,
                           plugin_ipc::serialize_message(msg));
    });
    m_backend->set_host_table_callback(
        [self](const QString& title, const QStringList& columns,
               const QList<QStringList>& rows) {
            pbmsg::HostShowTable msg;
            msg.set_title(title.toStdString());
            for (const QString& c : columns) msg.add_columns(c.toStdString());
            for (const QStringList& row : rows) {
                auto* r = msg.add_rows();
                for (const QString& c : row) r->add_cells(c.toStdString());
            }
            // 表格过大装不进帧上限:丢弃告警,不让 encode 失败断开连接
            if (msg.ByteSizeLong() > size_t(plugin_ipc::kMaxIpcFrame) - 64) {
                qWarning() << "PluginHost: showTable payload too large,"
                              " dropped";
                return;
            }
            self->send_message(plugin_ipc::MsgType::HostShowTable,
                               plugin_ipc::serialize_message(msg));
        });
    // 当前主题/语言(PanelReset 重初始化后恢复;start 时为缺省值,
    // HelloAck 后 manager 会发 UiEnvironment 覆盖)
    m_backend->set_ui_dark(m_ui_dark);
    m_backend->set_ui_english(m_ui_english);
}

void PluginHost::account_parse(const ParseResult& r, bool err_empty,
                               qint64 frame_no) {
    if (err_empty && r.accept) {
        ++m_accept;
        // 诊断面板:收集 Diagnosis 子节点(同原进程内引擎口径)
        if (m_manifest.panel.trimmed().toLower() == QLatin1String("diag")) {
            for (const auto& top : r.msdu.tree) {
                if (top.name != QLatin1String("Diagnosis")) continue;
                for (const auto& c : top.children) {
                    if (m_pending_alarms.size() >= 500) break;
                    m_pending_alarms.append({frame_no, c.name, c.value});
                }
            }
            if (m_pending_alarms.size() >= 200) send_diag_alarms();
        }
    } else {
        ++m_reject;
    }
}

void PluginHost::send_diag_alarms() {
    if (m_pending_alarms.isEmpty() || !m_hello_done) return;
    pbmsg::DiagAlarms msg;
    for (const PendingAlarm& a : m_pending_alarms) {
        auto* out = msg.add_alarms();
        out->set_frame_no(a.frame_no);
        out->set_name(a.name.toStdString());
        out->set_value(a.value.toStdString());
    }
    m_pending_alarms.clear();
    send_message(plugin_ipc::MsgType::DiagAlarms,
                 plugin_ipc::serialize_message(msg));
}

void PluginHost::flush_panel_periodic() {
    if (!m_hello_done) return;
    send_diag_alarms();
    pbmsg::PluginStats stats;
    stats.set_accept(m_accept);
    stats.set_reject(m_reject);
    send_message(plugin_ipc::MsgType::PluginStats,
                 plugin_ipc::serialize_message(stats));
}

void PluginHost::handle_panel_frame(const QByteArray& payload) {
    if (!m_hello_done || !m_backend) return;
    pbmsg::PanelFrame msg;
    if (!plugin_ipc::parse_message(payload, &msg)) {
        qWarning() << "PluginHost: dropping malformed PanelFrame";
        return;
    }
    BplcFrame frame;
    plugin_proto::from_proto(msg.frame(), &frame);
    // 生效外置解析器同帧已走 ParseRequest 并记账:不重剖(状态只推进
    // 一次)。键消费后移除,同键的后续真帧仍可剖。
    const QByteArray key = panel_frame_key(frame);
    if (m_recent_parse_keys.remove(key)) {
        m_recent_parse_order.removeAll(key);
        return;
    }
    // 纯分析身份不逐帧 parse(manager 已过滤,此处防御同口径)
    if (!m_manifest.has_parser && m_manifest.protocol_id.isEmpty()) return;
    ParseFilter filter;
    QString err;
    ParseResult r;
    bool threw = false;
    try {
        r = m_backend->parse(frame, m_panel_msdu, filter, &err);
    } catch (const std::exception& e) {
        qWarning() << "PluginHost: panel parse threw:" << e.what();
        threw = true;
    } catch (...) {
        qWarning() << "PluginHost: panel parse threw unknown exception";
        threw = true;
    }
    account_parse(r, err.isEmpty() && !threw, frame.decoded_index);
}

void PluginHost::handle_text_request(const QByteArray& payload) {
    pbmsg::TextRequest req;
    if (!plugin_ipc::parse_message(payload, &req)) {
        qWarning() << "PluginHost: dropping malformed TextRequest";
        return;
    }
    pbmsg::TextResponse resp;
    resp.set_seq(req.seq());
    if (m_hello_done && m_backend) {
        try {
            QString err;
            const QString text = m_backend->call_text_function(
                req.function().c_str(), &err);
            resp.set_ok(err.isEmpty());
            resp.set_text((err.isEmpty() ? text : err).toStdString());
        } catch (const std::exception& e) {
            qWarning() << "PluginHost: call_text_function threw:" << e.what();
            resp.set_text(QStringLiteral("plugin exception: %1")
                              .arg(QString::fromUtf8(e.what()))
                              .toStdString());
        } catch (...) {
            resp.set_text("plugin exception: unknown");
        }
    } else {
        resp.set_text("not ready");
    }
    // 超帧上限的文本(报告类面板常见)截断带标记回包,不让整帧编码
    // 失败断连禁用插件;ok 原样保留,错误文本截断后仍是错误。
    resp.set_text(truncate_text_response(
                      QString::fromStdString(resp.text()))
                      .toStdString());
    send_message(plugin_ipc::MsgType::TextResponse,
                 plugin_ipc::serialize_message(resp));
}

void PluginHost::handle_panel_reset() {
    if (!m_hello_done || !m_backend) return;
    // 完整重初始化(同原进程内引擎 reset_all):面板累计状态清零。
    guard_backend("panel reset shutdown",
                  [&] { m_backend->shutdown(); });
    QString err;
    bool ok = false;
    try {
        ok = m_backend->initialize(m_manifest, &err);
        // 重初始化后身份须仍与清单一致(同 start 口径):脚本文件被
        // 换成另一协议时不能顶着旧注册 id 继续应答。
        if (ok && m_backend->protocol_id() != m_manifest.protocol_id) {
            err = QStringLiteral("protocolId mismatch: manifest=%1 "
                                 "backend=%2")
                      .arg(m_manifest.protocol_id,
                           m_backend->protocol_id());
            ok = false;
        }
    } catch (const std::exception& e) {
        err = QString::fromUtf8(e.what());
    } catch (...) {
        err = QStringLiteral("unknown exception");
    }
    if (!ok) {
        // shutdown 已执行、后端不可用:若留在连接里,后续每帧只会
        // 静默 reject,用户整屏拒帧却看不到插件已坏。按崩溃语义
        // 断开并退出 host,manager 随即禁用该插件(状态信号/插件
        // 列表未加载徽标可见,生效解析器停采集并提示重新选择),
        // 与 host 崩溃/断连同一条既有通道。
        qWarning() << "PluginHost: panel reset re-initialize failed:" << err
                   << "- exiting so the plugin is disabled visibly";
        m_socket.abort();
        QCoreApplication::exit(4);
        return;
    }
    apply_backend_hooks();  // 回调/环境恢复(shutdown 可能清掉注入)
    m_panel_msdu = MsduState();
    m_accept = 0;
    m_reject = 0;
    m_pending_alarms.clear();
    m_recent_parse_keys.clear();
    m_recent_parse_order.clear();
    flush_panel_periodic();  // 统计立即归零回传,面板不等下一周期
}

void PluginHost::handle_message(plugin_ipc::MsgType t,
                                const QByteArray& payload) {
    switch (t) {
    case plugin_ipc::MsgType::MsduInfoFeed:
        handle_msdu_feed(payload);
        break;
    case plugin_ipc::MsgType::ParserActivated: {
        // A-2:窗口显示在选择协议并应用时确定,不等首帧。只发给已完成
        // 握手的插件;与 HelloAck 同 socket 按序到达,正常情况下
        // m_hello_done 恒真。载荷损坏时丢弃 + 告警(不误关窗口)。
        pbmsg::ParserActivated msg;
        if (!plugin_ipc::parse_message(payload, &msg)) {
            qWarning() << "PluginHost: dropping malformed ParserActivated";
            break;
        }
        if (m_hello_done && m_backend)
            guard_backend("on_parser_activated",
                          [&] { m_backend->on_parser_activated(msg.active()); });
        break;
    }
    case plugin_ipc::MsgType::ResetDissector:
        // A-9:新采集/回放等重建分发器时广播;只发给已完成握手的插件,
        // 与 HelloAck 同 socket 按序到达,正常情况下 m_hello_done 恒真。
        if (m_hello_done && m_backend)
            guard_backend("on_dissect_reset",
                          [&] { m_backend->on_dissect_reset(); });
        break;
    case plugin_ipc::MsgType::PluginMessage: {
        // 总线投递:主进程中转来的其他插件消息。载荷损坏丢弃 + 告警;
        // 后端回调异常经 guard_backend 隔离(A-10),不杀 host。
        pbmsg::PluginMessage msg;
        if (!plugin_ipc::parse_message(payload, &msg)) {
            qWarning() << "PluginHost: dropping malformed PluginMessage";
            break;
        }
        if (m_hello_done && m_backend)
            guard_backend("on_plugin_message", [&] {
                m_backend->on_plugin_message(
                    QString::fromStdString(msg.from()),
                    QString::fromStdString(msg.topic()),
                    QByteArray(msg.payload().data(),
                               int(msg.payload().size())));
            });
        break;
    }
    case plugin_ipc::MsgType::HelloAck: {
        pbmsg::HelloAck ack;
        if (!plugin_ipc::parse_message(payload, &ack)) {
            qWarning() << "PluginHost: malformed HelloAck";
            QCoreApplication::exit(3);
            break;
        }
        // registration_id:manager 握手时赋予的注册唯一 id(空 = 未注册)
        m_registration_id = QString::fromStdString(ack.registration_id());
        m_hello_done = ack.ok();
        if (!ack.ok()) {
            qWarning() << "PluginHost: handshake rejected:"
                       << QString::fromStdString(ack.reason());
            QCoreApplication::exit(3);
        }
        break;
    }
    case plugin_ipc::MsgType::ParseRequest:
        handle_parse_request(payload);
        break;
    case plugin_ipc::MsgType::PanelFrame:
        handle_panel_frame(payload);
        break;
    case plugin_ipc::MsgType::TextRequest:
        handle_text_request(payload);
        break;
    case plugin_ipc::MsgType::PanelReset:
        handle_panel_reset();
        break;
    case plugin_ipc::MsgType::FrameSelected: {
        pbmsg::FrameSelected msg;
        if (!plugin_ipc::parse_message(payload, &msg)) {
            qWarning() << "PluginHost: dropping malformed FrameSelected";
            break;
        }
        if (m_hello_done && m_backend)
            guard_backend("notify_frame_selected", [&] {
                m_backend->notify_frame_selected(msg.frame_index(),
                                                 msg.force_history());
            });
        break;
    }
    case plugin_ipc::MsgType::UiEnvironment: {
        pbmsg::UiEnvironment msg;
        if (!plugin_ipc::parse_message(payload, &msg)) {
            qWarning() << "PluginHost: dropping malformed UiEnvironment";
            break;
        }
        m_ui_dark = msg.dark();
        m_ui_english = msg.english();
        if (m_backend)
            guard_backend("set_ui_environment", [&] {
                m_backend->set_ui_dark(m_ui_dark);
                m_backend->set_ui_english(m_ui_english);
            });
        break;
    }
    case plugin_ipc::MsgType::RenderRequest:
        handle_render_request(payload);
        break;
    case plugin_ipc::MsgType::GraphicsEventMsg:
        handle_graphics_event(payload);
        break;
    case plugin_ipc::MsgType::Ping: {
        pbmsg::Ping ping;
        if (!plugin_ipc::parse_message(payload, &ping)) break;
        pbmsg::Pong pong;
        pong.set_seq(ping.seq());
        send_message(plugin_ipc::MsgType::Pong,
                     plugin_ipc::serialize_message(pong));
        break;
    }
    case plugin_ipc::MsgType::Shutdown:
        QCoreApplication::quit();
        break;
    default:
        // 未知类型(新宿主的新消息):忽略并计数,不停用插件
        ++m_unknown_message;
        qWarning() << "PluginHost: ignoring unknown message type" << int(t);
        break;
    }
}

void PluginHost::handle_msdu_feed(const QByteArray& payload) {
    // feed 只发给已完成握手的插件;HelloAck 与 feed 走同一 socket、按序
    // 到达,正常情况下 m_hello_done 恒真。万一竞态先到(worker 线程的 feed
    // 排队抢在 HelloAck 之前),丢弃该帧即可(best-effort,不补发)。
    if (!m_hello_done || !m_backend) return;
    MsduInfo msdu;
    plugin_ipc::MsduFeedMeta meta;
    if (!plugin_feed::decode_msdu_feed(payload, &msdu, &meta)) {
        // 解码失败:丢弃 + 告警,不回复、不停用插件(feed 由 manager 生成,
        // 损坏是 manager 侧 bug,不是插件 bug)。
        qWarning() << "PluginHost: dropping malformed MsduInfoFeed";
        return;
    }
    guard_backend("on_msdu_info",
                  [&] { m_backend->on_msdu_info(msdu, meta); });
}

void PluginHost::handle_parse_request(const QByteArray& payload) {
    pbmsg::ParseRequest req;
    if (!plugin_ipc::parse_message(payload, &req)) {
        // 请求载荷损坏是宿主(manager)侧问题:无 seq 可回,丢弃告警,
        // manager 侧按超时处理,不杀 host。
        qWarning() << "PluginHost: dropping malformed ParseRequest";
        return;
    }
    BplcFrame frame;
    MsduState msdu;
    ParseFilter filter;
    DisplayContext display;
    plugin_proto::from_proto(req.frame(), &frame);
    plugin_proto::from_proto(req.msdu_state(), &msdu);
    plugin_proto::from_proto(req.filter(), &filter);
    plugin_proto::from_proto(req.display_context(), &display);

    // ParseResponse{seq, ok, result, msdu_state}:ok 只表示 host 正常
    // 应答(正常拒帧 accept=false 也 ok=true,accept/reject_reason 在
    // result 内);异常/未就绪 ok=false 且 result 带原因、msdu_state
    // 回传输入状态。
    bool ok = true;
    ParseResult r;
    if (!m_hello_done || !m_backend) {
        ok = false;
        r.accept = false;
        r.reject_reason = QStringLiteral("not ready");
    } else {
        // A-10:native 插件 parse() 抛 C++ 异常时接住,以 accept=false +
        // 异常文本回复(manager 侧 reject_reason),host 存活、后续请求
        // 照常应答;不接住则异常穿过事件循环杀 host、帧丢失且插件被
        // 当崩溃停用。Lua 已有 protected entry、JS 错误是 QJSValue,
        // 本层一处覆盖全部后端。
        try {
            QString err;
            m_backend->set_display_context(display);
            r = m_backend->parse(frame, msdu, filter, &err);
            // 面板记账(3A 单实例):生效解析器的这次 parse 即面板那次,
            // PanelFrame 同帧去重不再剖。probe 重剖不计、不作去重锚。
            if (!req.probe()) {
                account_parse(r, err.isEmpty(), display.row_index);
                const QByteArray key = panel_frame_key(frame);
                if (!m_recent_parse_keys.contains(key)) {
                    m_recent_parse_keys.insert(key);
                    m_recent_parse_order.append(key);
                    while (m_recent_parse_order.size() > 8192)
                        m_recent_parse_keys.remove(
                            m_recent_parse_order.takeFirst());
                }
            }
        } catch (const std::exception& e) {
            qWarning() << "PluginHost: parse threw:" << e.what();
            ok = false;
            r = ParseResult();
            r.accept = false;
            r.reject_reason = QStringLiteral("plugin exception: %1")
                                  .arg(QString::fromUtf8(e.what()));
            if (!req.probe()) account_parse(r, false, display.row_index);
        } catch (...) {
            qWarning() << "PluginHost: parse threw unknown exception";
            ok = false;
            r = ParseResult();
            r.accept = false;
            r.reject_reason = QStringLiteral("plugin exception: unknown");
            if (!req.probe()) account_parse(r, false, display.row_index);
        }
    }
    pbmsg::ParseResponse resp;
    resp.set_seq(req.seq());
    resp.set_ok(ok);
    if (!plugin_proto::to_proto(r, resp.mutable_result())) {
        // 字段树超预算等转换失败:回失败响应,不发出半截帧让 manager
        // 误判损坏停用。
        qWarning() << "PluginHost: ParseResponse convert failed";
        resp.Clear();
        resp.set_seq(req.seq());
        resp.set_ok(false);
        ParseResult fr;
        fr.accept = false;
        fr.reject_reason = QStringLiteral("plugin response serialize failed");
        plugin_proto::to_proto(fr, resp.mutable_result());
        plugin_proto::to_proto(MsduState(), resp.mutable_msdu_state());
    } else {
        plugin_proto::to_proto(msdu, resp.mutable_msdu_state());
    }
    send_message(plugin_ipc::MsgType::ParseResponse,
                 plugin_ipc::serialize_message(resp));
}

void PluginHost::handle_render_request(const QByteArray& payload) {
    pbmsg::RenderRequest req;
    if (!plugin_ipc::parse_message(payload, &req)) {
        qWarning() << "PluginHost: dropping malformed RenderRequest";
        return;
    }
    pbmsg::RenderResponse resp;
    resp.set_seq(req.seq());
    // A-10:has_graphics/render_graphics 同 parse 一样隔离异常,
    // 以失败回复代替杀 host。
    bool graphics = false;
    guard_backend("has_graphics",
                  [&] { graphics = m_backend && m_backend->has_graphics(); });
    if (m_hello_done && m_backend && graphics) {
        try {
            QString err;
            const QImage img =
                m_backend->render_graphics(req.width(), req.height(), &err);
            Q_UNUSED(err);
            if (!img.isNull()) {
                // 显式 PNG 字节(契约 image_png),替代 QDataStream<<QImage
                // 私有布局。
                QByteArray png;
                QBuffer buf(&png);
                if (buf.open(QIODevice::WriteOnly) && img.save(&buf, "PNG")) {
                    if (png.size() <= kResponsePayloadBudget) {
                        resp.set_ok(true);
                        resp.set_image_png(png.constData(),
                                           size_t(png.size()));
                    } else {
                        // PNG 超帧上限:以失败回包(manager 按渲染失败
                        // 回调面板),不发超限帧断连禁用插件;下一次
                        // 渲染请求照常应答。
                        qWarning() << "PluginHost: render PNG" << png.size()
                                   << "bytes exceeds IPC frame limit,"
                                      " replying failure";
                    }
                }
            }
        } catch (const std::exception& e) {
            qWarning() << "PluginHost: render_graphics threw:" << e.what();
        } catch (...) {
            qWarning() << "PluginHost: render_graphics threw unknown exception";
        }
    }
    send_message(plugin_ipc::MsgType::RenderResponse,
                 plugin_ipc::serialize_message(resp));
}

void PluginHost::handle_graphics_event(const QByteArray& payload) {
    pbmsg::GraphicsEventMsg msg;
    if (!plugin_ipc::parse_message(payload, &msg)) {
        qWarning() << "PluginHost: dropping malformed GraphicsEventMsg";
        return;
    }
    GraphicsEvent e;
    plugin_proto::from_proto(msg.event(), &e);
    pbmsg::EventAck ack;
    ack.set_seq(msg.seq());
    // A-10:同 render,异常隔离后以 false 回复。
    bool graphics = false;
    guard_backend("has_graphics",
                  [&] { graphics = m_backend && m_backend->has_graphics(); });
    if (m_hello_done && m_backend && graphics) {
        try {
            QString err;
            ack.set_needs_redraw(m_backend->handle_graphics_event(e, &err));
            Q_UNUSED(err);
        } catch (const std::exception& ex) {
            qWarning() << "PluginHost: handle_graphics_event threw:" << ex.what();
        } catch (...) {
            qWarning() << "PluginHost: handle_graphics_event threw unknown exception";
        }
    }
    send_message(plugin_ipc::MsgType::EventAck,
                 plugin_ipc::serialize_message(ack));
}
