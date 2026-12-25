/// @file plugin_host.h
/// @brief bplc-plugin-host:插件宿主进程(加载插件,经 IPC 服务主程序)
/// @details 支持多种 runtime(native/js/lua),通过 IPluginBackend 抽象。
#ifndef BPLC_PLUGIN_HOST_H
#define BPLC_PLUGIN_HOST_H

#include <QObject>
#include <QLocalSocket>
#include <QByteArray>
#include <QList>
#include <QSet>

#include "iprotocolparser.h"  // MsduState / ParseResult(面板统计)

#include "plugin_manifest.h"
#include "plugin_ipc.h"

class IPluginBackend;
class QTimer;

/// @brief 插件宿主:加载一个插件,处理主程序的 IPC 请求
class PluginHost : public QObject {
    Q_OBJECT
public:
    explicit PluginHost(const QString& socket_name, const QString& plugin_dir,
                        QObject* parent = nullptr);
    ~PluginHost() override;

    /// @brief 启动:加载插件 + 连接主程序。false=启动失败(调用方退出非0)
    bool start(QString* err);
    /// @brief 运行事件循环直到退出
    int exec();
    /// @brief manager 在 HelloAck 里给的注册唯一 id(空 = 未注册外置解析器);
    ///        A-1 MsduInfo feed 接入时用它标识本次注册
    QString registration_id() const { return m_registration_id; }

private slots:
    void on_connected();
    void on_ready_read();
    void on_disconnected();
    void on_socket_error(QLocalSocket::LocalSocketError e);

private:
    void send_message(plugin_ipc::MsgType t, const QByteArray& payload);
    /// @brief 分发一帧。payload 为 plugin_wire.proto 对应 message 字节。
    void handle_message(plugin_ipc::MsgType t, const QByteArray& payload);
    void handle_parse_request(const QByteArray& payload);
    /// @brief 3A 面板喂帧:后端 parse 一次(生效解析器同帧去重)+ 统计/告警
    void handle_panel_frame(const QByteArray& payload);
    void handle_text_request(const QByteArray& payload);
    /// @brief 面板重置:后端完整重初始化 + 统计/告警/MSDU 状态清零
    void handle_panel_reset();
    /// @brief 把回调(重绘/总线/跳帧/弹表)与当前环境注入后端
    ///        (start 与 PanelReset 重初始化后各调一次)
    void apply_backend_hooks();
    /// @brief 一次后端 parse 的面板记账:accept/reject + diag 告警收集
    void account_parse(const ParseResult& r, bool err_empty, qint64 frame_no);
    /// @brief 周期 flush:PluginStats + 待发 DiagAlarms(500 ms)
    void flush_panel_periodic();
    void send_diag_alarms();
    void handle_render_request(const QByteArray& payload);
    void handle_graphics_event(const QByteArray& payload);
    /// @brief A-1 feed:解 protobuf MsduInfoFeed,调后端 on_msdu_info
    void handle_msdu_feed(const QByteArray& payload);

    QString            m_socket_name;
    PluginManifest     m_manifest;
    IPluginBackend*    m_backend = nullptr;  ///< 拥有
    QLocalSocket       m_socket;
    QByteArray         m_rx_buf;
    qint64             m_rx_discard_remaining = 0;  ///< 超帧上限帧待丢弃字节
    bool               m_hello_done = false;
    // ---- 3A 面板状态(原进程内引擎 PluginWorker 的对应物,现居 host) ----
    MsduState          m_panel_msdu;      ///< 面板 parse 的 MSDU 重组状态
    qint64             m_accept = 0;
    qint64             m_reject = 0;
    struct PendingAlarm { qint64 frame_no; QString name; QString value; };
    QList<PendingAlarm> m_pending_alarms;
    QTimer*            m_flush_timer = nullptr;
    bool               m_ui_dark = true;    ///< UiEnvironment 当前值(缺省同后端)
    bool               m_ui_english = false;
    /// @brief 生效解析器去重:最近非 probe ParseRequest 的帧键
    ///        (arrival_us|NTB timestamp|raw_wire),PanelFrame 同键不重剖。
    ///        有界 FIFO,防无界增长。
    QSet<QByteArray>   m_recent_parse_keys;
    QList<QByteArray>  m_recent_parse_order;
    quint64            m_unknown_message = 0;  ///< 未知 MsgType 忽略计数(诊断)
    QString            m_registration_id;  ///< HelloAck 回的注册唯一 id(空 = 未注册)
};

#endif // BPLC_PLUGIN_HOST_H
