/// @file plugin_manager.h
/// @brief PluginManager:主程序侧插件管理(扫描/启动/监控/IPC)
/// @details 职责:
///   - 扫描 plugins/ 目录,读取 plugin.json
///   - 为每个插件创建 QLocalServer,启动 bplc-plugin-host 子进程
///   - 握手校验(api_version),注册协议到工厂
///   - 同步 IPC 解析(worker 线程调用,阻塞等待)
///   - 线程模型:管理器自有一条 IPC 线程("PluginIpc")。每个插件的
///     QLocalServer/QLocalSocket 都在该线程创建、连接、读写;
///     on_host_ready_read(IPC 线程)是唯一收包点,ParseResponse/
///     RenderResponse/EventAck 按 seq 投递:同步请求(仅 worker 线程的
///     解析)用 QWaitCondition 等待;GUI 线程的图形请求(渲染/图形事件)
///     一律异步——登记 seq + 回调后立即返回,IPC 线程收到响应后排队投递
///     到 GUI 线程执行回调,超时由 GUI 线程的扫描定时器判定。GUI 线程
///     从不阻塞等待插件 IPC。任何线程的
///     写请求都经排队调用交给 IPC 线程写出(QLocalSocket 非线程安全)。
///     Pong 在 IPC 线程只更新原子时间戳;其余非响应消息(Hello/
///     RequestRedraw)与断线通知排队到 GUI 线程处理(注册协议、发信号、
///     触碰视图)。QProcess、心跳定时器留在 GUI 线程。m_plugins 由读写锁保护。
///   - 心跳 + 崩溃检测(进程退出/心跳超时 → 禁用插件并通知)
#ifndef BPLC_PLUGIN_MANAGER_H
#define BPLC_PLUGIN_MANAGER_H

#include <QObject>
#include <QHash>
#include <QImage>
#include <QPointer>
#include <QMap>
#include <QMutex>
#include <QReadWriteLock>
#include <QSet>
#include <QTimer>
#include <QWaitCondition>

#include <atomic>
#include <functional>

#include "bplcframe.h"
#include "graphics_event.h"
#include "iprotocolparser.h"
#include "plugin_ipc.h"
#include "plugin_manifest.h"

class QLocalServer;
class QLocalSocket;
class QProcess;
class QThread;
class PluginGraphicsView;

/// @brief 诊断告警行(插件 parse 结果 Diagnosis 子节点,host 收集后批量回传)
struct PluginDiagAlarm {
    qint64  frame_no = 0;
    QString name;
    QString value;
};
Q_DECLARE_METATYPE(PluginDiagAlarm)

/// @brief 插件加载结果(面板创建信息;起由 manager 按清单 + Hello
///        实际图形能力组装,替代原进程内引擎的同名结构)
struct PluginLoadedInfo {
    QString plugin_id;      ///< manifest.name(身份键)
    QString display_name;   ///< 本地化显示名
    QString description;    ///< 本地化描述
    QString panel;          ///< 面板类型: topo|replay|diag|report|stats
    QString panel_function; ///< 文本类面板调用的脚本函数名(可空)
    QString protocol_id;
    bool    has_graphics = false;  ///< 后端实际图形能力(Hello 上报)
    bool    ok = false;
    QString error;
};
Q_DECLARE_METATYPE(PluginLoadedInfo)

/// 本头文件提供异步图形 API(request_render_async / send_graphics_event_async)
#define BPLC_PLUGIN_ASYNC_GRAPHICS 1

/// @brief 异步请求的结果(IPC 线程解码,GUI 线程交给回调)
struct PluginAsyncResult {
    bool ok = false;          ///< false = 超时/断线/停用/停机
    QImage image;             ///< 渲染结果(仅渲染请求)
    bool needs_redraw = false;  ///< 图形事件 ack(仅事件请求)
    QString text;             ///< 文本结果/错误文本(仅文本请求;ok=false 时为错误)
};

/// @brief 登记中的异步请求(受 PluginRuntime::ipc_mutex 保护)
struct PluginAsyncRequest {
    enum Kind : quint8 { Render, Event, Text };
    Kind kind = Render;
    QPointer<QObject> ctx;    ///< 回调上下文:已销毁则不回调(只在 GUI 线程解引用)
    std::function<void(const PluginAsyncResult&)> cb;  ///< 只在 GUI 线程调用
    qint64 deadline_ms = 0;   ///< 超时时刻(steady 时钟,ms)
    int render_w = 0;         ///< Render:请求的面板像素宽(0 = 未指定,不校验)
    int render_h = 0;         ///< Render:请求的面板像素高
};

/// @brief 单个插件的运行时状态
struct PluginRuntime {
    PluginManifest manifest;
    QProcess*     process = nullptr;
    QLocalServer* server = nullptr;   ///< 仅 IPC 线程创建/访问/释放
    QLocalSocket* socket = nullptr;   ///< host 连接(仅 IPC 线程读写,其他线程勿碰)
    QByteArray    rx_buf;             ///< 收包缓冲(仅 IPC 线程)
    qint64        rx_discard_remaining = 0;  ///< 超帧上限帧待丢弃字节(仅 IPC 线程;流式丢弃不缓冲)
    std::atomic<bool> oversize_parse_response{false};  ///< 超限 ParseResponse 已丢弃:等待方按协议错误醒来,不等超时
    std::atomic<bool> corrupt_parse_response{false};  ///< ParseResponse proto 解析失败(seq 不可知):等待方按协议错误醒来
    std::atomic<qint64> queued_best_effort_bytes{0};  ///< 已排队未写 feed/总线字节(入队前预留,防队列无界)
    QMutex        ipc_mutex;          ///< 保护 waiting/responses(请求线程 ↔ IPC 收包)
    QWaitCondition resp_cv;           ///< 响应到达/插件停用时唤醒等待中的请求
    QSet<quint64> waiting;            ///< 等待响应中的请求 seq
    QHash<quint64, QByteArray> responses;  ///< seq → 响应帧(含类型字节)
    QHash<quint64, PluginAsyncRequest> async_reqs;  ///< 异步图形请求 seq → 回调
    std::atomic<quint64> seq{0};
    std::atomic<bool> ready{false};     ///< 握手完成
    std::atomic<bool> disabled{false};  ///< 崩溃/错误后禁用
    /// @brief 握手时 host 声明的能力位(plugin_ipc::kCapability*;0 = 未声明/旧版 host)
    /// @details 只在握手时写一次:GUI 线程持 m_plugins_lock 写锁写入,
    ///          写后才置 ready(原子)。跨线程读须持读锁,或先观察到
    ///          ready 为真再读(ready 的原子写/读构成同步边)。
    quint32 capabilities = 0;
    /// @brief manager 在握手时赋予的注册唯一 id(插件的注册名 = manifest.name);
    ///        空 = 未注册外置解析器。注册表归属与下拉框选择键都用它,不再用
    ///        裸 protocol_id:同一插件重启后 id 不变(已保存的选择仍有效),
    ///        两个插件提供同一协议 id 时归属不同,不再相撞
    /// @details 同 capabilities:握手时 GUI 线程持 m_plugins_lock 写锁
    ///          写一次、写后才置 ready;跨线程读须持读锁(见
    ///          registration_id_of),或先观察到 ready 为真再读。
    ///          重复 Hello 不重写本字段。
    QString registration_id;
    std::atomic<bool> connected{false}; ///< host 已连上且未断开(IPC 线程写,任意线程读)
    std::atomic<bool> retired{false}; ///< stop_all 已退役:对象本体延迟到
                                      ///< 管理器析构才释放(见 stop_all)
    QString       disable_reason;     ///< 仅 GUI 线程读写
    /// @brief 文本请求失败退避(仅 GUI 线程读写):func → 最近错误/重试时刻/连败数
    /// @details 旧 host 不识 TextRequest 时请求只会超时,回放面板 1 s
    ///          一拉会反复刷 ERROR 并占用 host;同 func 连败后指数退避
    ///          (2 s 起翻倍、上限 30 s),退避期内不发 IPC、立即回同一
    ///          ERROR(面板不悬死、内容不刷屏);成功即清该 func 记录。
    struct TextFailState {
        QString error;
        qint64  retry_after_ms = 0;  ///< steady_ms 基准
        int     streak = 0;
    };
    QMap<QString, TextFailState> text_failures;
    bool          has_graphics_actual = false;  ///< Hello 上报的后端实际图形能力(仅 GUI 线程读写)
    bool          load_pending = false;  ///< 已启动未 ready/未失败:load_finished 待定计数(仅 GUI)
    bool          load_info_emitted = false;  ///< plugin_loaded 已发(ready 或失败,只发一次;仅 GUI)
    /// @brief 最近一次 Pong 的单调时钟时刻(ms,steady_ms 基准)
    /// @details 旧实现用 QDateTime::currentMSecsSinceEpoch()(墙钟):系统时间被
    ///          NTP 回拨/用户改时间时,now - last_pong 会变成负数或跳变,
    ///          心跳要么永不超时(卡死 host 一直活着)要么瞬间误杀。
    std::atomic<qint64> last_pong_ms{0};
    /// @brief 第一枚"尚未被 Pong 应答"的 Ping 的单调时刻(ms);0 = 无未应答 Ping
    /// @details 超时必须从这枚 Ping 起算,而不是从最近一次 Pong 起算:
    ///          旧实现 now - last_pong 在"Ping 已发出但 host 已卡死"时,
    ///          计时起点是上一枚 Pong,等于把超时窗口白白多算一个 Ping 间隔。
    std::atomic<qint64> first_unanswered_ping_ms{0};
    /// @brief 最近一次活动(单调时钟 ms):解析/图形请求或握手完成(L9 空闲退避时钟)
    /// @details Pong 本身不算活动(否则每次 Ping 都会复位空闲,退避永不生效)
    std::atomic<qint64> last_activity_ms{0};
    /// @brief 最近一次 Ping 发出(单调时钟 ms;供空闲节奏门控)
    std::atomic<qint64> last_ping_ms{0};
    /// @brief 已发 Ping 数(测试/诊断用)
    std::atomic<quint64> ping_count{0};
    /// @brief 最近一枚 Ping 的 seq(Pong 校验:seq 为 0 或大于此值即伪造/错位)
    std::atomic<quint64> last_ping_seq{0};
};

/// @brief restart_all() 的返回:一键重加载的计数口径
/// @details 只统计 meta.json 启用的插件(attempted):已禁用插件跳过,
///          不计入 attempted 也不计入 ok,只计 skipped_disabled(运行中
///          的先停掉)。ok < attempted 即有启用插件重启失败。
struct PluginRestartAllResult {
    int attempted = 0;        ///< 尝试重启的启用插件数
    int ok = 0;               ///< 其中成功重启数
    int skipped_disabled = 0; ///< 跳过的已禁用插件数(不算失败)
};

/// @brief 插件管理器(单例,主线程)
class PluginManager : public QObject {
    Q_OBJECT
public:
    static PluginManager& instance();

    /// @brief 扫描并启动 plugins_dir 下所有插件
    /// @details meta.json enabled=false 的插件跳过(用户主动禁用,重启
    ///          也不恢复);见 start_plugin 的 gate 注释。
    ///          已在运行的禁用插件会被真正停掉(不只是不重新拉起)。
    ///          同 name 冲突一律 qWarning 点名目录:同根目录重名先到
    ///          先得、后者跳过;跨根目录以后扫目录为准替换清单;运行
    ///          中同名来自新目录时跳过新目录、保留运行中实例。
    ///          目录按 canonicalFilePath 去重:符号链接/相对路径指向同一
    ///          插件目录时只加载一次,不会覆盖并泄漏旧 Runtime。
    void load_all(const QString& plugins_dir);
    /// @brief 扫描并启动多个插件根目录下的所有插件(同上,多目录版)
    /// @details 各目录按序扫描;同一 name 出现在多个目录时以后面的为准
    ///          (后来居上:市场安装目录后扫,用户新装的插件优先于随
    ///          程序分发的同名插件)。
    ///          目录本身先按 canonicalFilePath 去重。
    void load_all(const QStringList& plugins_dirs);
    /// @brief 重启插件 host 子进程(供插件市场对话框的重启按钮调用,GUI 线程)
    /// @details 运行中的插件:先走 disable_plugin 异步杀进程并退役旧运行时,
    ///          再用登记的清单重建;已禁用插件:直接用登记的清单重建。
    ///          清单在 start_plugin 成功时登记(见 m_known_manifests)。
    ///          重建走 start_plugin 全新运行时:握手完成后 ready 置真、
    ///          解析器重新注册,走现有路径。
    ///          启用状态以磁盘最新 meta.json 为准(启动后用户可能在市场
    ///          对话框改动开关,登记的清单/运行中清单都可能已过期,故重读):
    ///          已禁用(meta.json enabled=false)的若在运行先停掉,然后
    ///          返回 true 表示"跳过",不是失败;true 也不代表握手已完成
    ///          (start_plugin 只等到进程启动,握手随后异步完成)。
    ///          注意两种 disabled 的区别:这里 gate 的是市场层开关
    ///          (PluginManifest::enabled);崩溃/断连置位的内部状态
    ///          (PluginRuntime::disabled)不在此 gate,重启应复活它。
    /// @param plugin_id 插件身份 = manifest.name(旧调用传 protocol_id
    ///        时仅在候选唯一时回退解析并告警;同 protocol_id 多插件
    ///        时拒绝,不撕错插件,精确重启须传 name)
    /// @return true=新 host 已启动(握手随后异步完成)或已禁用而跳过,
    ///         false=未知插件 / 插件目录已不存在 / 重建失败
    bool restart_plugin(const QString& plugin_id);
    /// @brief 一键重加载全部已知插件(串行,GUI 线程)
    /// @details 对登记的清单快照逐个调 restart_plugin:运行中的先停旧进程
    ///          再重建,已禁用的直接重建。逐个重建是串行的,start_plugin 的
    ///          waitForStarted(5000) 是上限不是每家必等 5 秒;不为并行改动
    ///          IPC/进程模型。只遍历 meta.json 启用的条目(以磁盘最新状态
    ///          为准,见 restart_plugin):已禁用的跳过(运行中的先停掉),
    ///          不计入 attempted/ok,只计 skipped_disabled。
    /// @return 计数见 PluginRestartAllResult
    PluginRestartAllResult restart_all();
    /// @brief 停掉全部插件 host 子进程并注销其解析器(退役式两遍处理,
    ///        见实现注释)。供应用退出与插件市场删除/更新旧版前调用——
    ///        host 进程映射着插件 DLL,不停机则 Windows 下删不掉旧目录。
    void stop_all();
    /// @brief 运行中插件的协议 id 列表(去重、非空;供 UI/配置)
    QStringList plugin_protocol_ids() const;
    /// @brief 运行中插件身份列表(manifest.name;纯分析插件也在内)
    QStringList plugin_names() const;
    /// @brief 协议 id 下是否有就绪插件(旧式就绪判定)
    /// @details 注册归属者就绪时为真;未声明 has_parser 的面板/旧版
    ///          插件就绪时亦为真(只表示插件就绪,不表示外置解析器
    ///          可用)。声明 has_parser 却未拿到注册归属者不算:归属者
    ///          失效后同 protocol_id 的未注册插件不得顶替生效解析器。
    ///          已绑定归属的选择请用带 registration_id 的重载精确判定。
    bool is_plugin_protocol(const QString& protocol_id) const;
    /// @brief 指定归属的外置解析器是否就绪(精确判定)
    /// @details registration_id 为空、归属运行时不存在、其
    ///          protocol_id/registration_id 与入参不符,或未就绪/已
    ///          禁用/已退役时一律为假,不以同 protocol_id 的其他
    ///          插件顶替。
    bool is_plugin_protocol(const QString& protocol_id,
                            const QString& registration_id) const;
    /// @brief 插件握手时声明的能力位(0 = 未声明/旧版 host);供探针与诊断用
    /// @param plugin_id 身份 name(或旧式 protocol_id:候选唯一才回退
    ///        并告警,多候选拒绝返回 0)
    quint32 plugin_capabilities(const QString& plugin_id) const;
    /// @brief 插件是否处于需重启状态(已禁用或已退役:清单已知但无运行中运行时)
    /// @details 供插件市场对话框在已安装列表显示“插件需要重启”徽标。
    ///          运行时存在时看 disabled 标志;运行时已退役则看清单是否登记过
    ///          (登记过 = 曾经启动成功,现已停用);从未启动过的返回 false。
    ///          清单目录已不存在(已卸载)一律返回 false。
    bool plugin_needs_restart(const QString& plugin_id) const;
    /// @brief 插件是否处于未加载状态(崩溃/断连/心跳或解析超时/握手失败后)
    /// @details 供插件市场已安装列表显示“未加载”徽标(///          定:崩掉的插件在插件列表属未加载),与协议错误/用户禁用
    ///          的“插件需要重启/已禁用”区分。集合只在 GUI 线程读写
    ///          (disable/ready/start 均在 GUI),查询亦限 GUI 线程。
    bool plugin_not_loaded(const QString& plugin_id) const;
    /// @brief 插件显示名(运行时或登记清单;未知/多候选 id 回退入参本身)
    /// @param plugin_id 身份 name(或旧式 protocol_id:候选唯一才回退并告警)
    /// @details 供 MainWindow 状态栏点名失效的外置解析器插件。
    QString plugin_display_name(const QString& plugin_id) const;

    /// @brief 经插件解析一帧(阻塞,worker 线程调用;直调语义)
    /// @details 直调语义:调用时刻解析当前注册归属者并落到它头上,
    ///          无归属者即失败,不回退同 protocol_id 的未注册插件。
    ///          已绑定归属的代理/选择不得用本重载(归属易主后会落到
    ///          新归属者),须用带 registration_id 的精确重载。
    /// @param probe 探针模式(导出字段树重剖等只读重剖):超时/响应损坏
    ///              只让本次调用失败,不禁用插件、不注销注册表、不发
    ///              plugin_status_changed——导出不应误触发停采集,插件
    ///              是否真失效由采集路径自己的解析判定
    /// @return ok=false 时 result.accept=false 且 reject_reason 置错误信息
    bool parse_via_plugin(const QString& protocol_id,
                        const BplcFrame& frame, MsduState& msdu,
                        const ParseFilter& filter, ParseResult* result,
                        const DisplayContext& display = DisplayContext(),
                        bool probe = false);
    /// @brief 经指定归属的插件解析一帧(阻塞,worker 线程调用;精确语义)
    /// @details 只落到 registration_id 指定的注册归属者:入参为空、
    ///          归属运行时不存在或其 protocol_id/registration_id 与
    ///          入参不符即失败,绝不以同 protocol_id 的其他插件
    ///          顶替。代理与导出重剖走本重载。
    bool parse_via_plugin(const QString& protocol_id,
                        const QString& registration_id,
                        const BplcFrame& frame, MsduState& msdu,
                        const ParseFilter& filter, ParseResult* result,
                        const DisplayContext& display = DisplayContext(),
                        bool probe = false);

    /// @brief A-1 MsduInfo feed:把一次内置解析结果广播给订阅者(任意线程
    ///        调用,典型是解析 worker 线程;best-effort,永不阻塞)
    /// @details 只发给 ready && !disabled && !retired && connected 且
    ///          声明了 subscribe_msdu_info 能力位的插件;调用方保证只在
    ///          内置解析结果上调用(r.accept 且 r.msdu.present,粒度门在
    ///          调用点)。无订阅者时不编码。feed 不算活动,不调
    ///          touch_activity(否则高频 feed 会把订阅者永远钉在"活动"
    ///          状态,心跳空闲退避失效)。慢订阅者由 post_feed_message
    ///          在 IPC 线程上按待写字节丢帧(背压,见实现)。
    void broadcast_msdu_feed(const ParseResult& r, const BplcFrame& frame);

    /// @brief A-2 外置解析器激活通知(任意线程调用,典型 GUI 线程;不阻塞)
    /// @details 窗口显示在选择协议并应用时确定,不等首帧:该插件的外置
    ///          解析器成为生效解析器且声明了 provides_windows 时,MainWindow
    ///          调本方法发 ParserActivated(true) 让插件开自己的窗口;切回
    ///          内置/注销/能力消失时发 false,插件收到后自己关窗(宿主不杀
    ///          插件进程)。写出经 post_message 排队到 IPC 线程,与 A-1
    ///          feed 同款,不阻塞调用方;best-effort,无 ack。
    /// @return true = 已排队发出;false = 未发(registration_id 为空 /
    ///         无此运行时 / registration_id 不匹配 / 未 ready / 已
    ///         禁用/退役/断开)。未 ready 时不发,
    ///         ready 到达后由 MainWindow 的状态翻转补发。
    bool notify_parser_activated(const QString& protocol_id,
                                 const QString& registration_id,
                                 bool active);

    /// @brief A-9 解剖重置广播(任意线程调用,典型 GUI 线程;不阻塞)
    /// @details 新采集/回放/协议切换/导入重建分发器时 MainWindow 调用:
    ///          给全部 ready && !disabled && !retired && connected 的
    ///          运行时发 ResetDissector,插件清跨帧状态(外置解析器重组、
    ///          feed 订阅者累计等)。写出经 post_message 排队到 IPC 线程;
    ///          best-effort,无 ack;重置不算解析活动,不调 touch_activity。
    ///          arch c52ed850 同名方法移植(arch 只发解剖器,ipc 无解剖器
    ///          资格概念,改发全部就绪运行时——feed 订阅者同样持有跨帧
    ///          状态;未实现 on_dissect_reset 的插件静默忽略)。
    void reset_dissectors();

    // ---- 插件间通讯(最小总线,arch c52ed850 移植) ----
    /// @brief 向指定 host 插件投递一条总线消息(按插件名寻址,任意线程
    ///        调用,不阻塞)
    /// @details 目标是 ready && !disabled && !retired && connected 的
    ///          运行时才经 post_message 排队发出;同名多运行时取先到
    ///          的一个(arch 语义)。总线不算解析活动,不调
    ///          touch_activity。防灌:payload 超 512 KiB 或发送方超
    ///          100 条/秒直接丢弃(见 plugin_ipc 限流器,告警节流)。
    /// @return true = 已排队发出;false = 目标不存在/未就绪/超限丢弃
    bool send_plugin_message(const QString& to_name, const QString& from_name,
                             const QString& topic, const QByteArray& payload);

    // ---- 面板(单实例:面板也走 host 进程,不再有进程内第二份) ----
    /// @brief 面板喂帧:把一帧显示帧广播给会 parse 的插件(has_parser
    ///        或有 protocol_id;纯分析插件走 MsduInfoFeed 订阅,不在此列)
    /// @details GUI 线程调用(EntryBuilder 补齐帧序号/时刻后),best-effort
    ///        不阻塞:排队到 IPC 线程写出,背压与 feed 同款丢帧计数。
    ///        frame.data 映射为 raw_wire(插件 API 事实契约:原始线帧)。
    ///        生效外置解析器同帧已走 ParseRequest,host 侧去重不重剖,
    ///        统计/告警在那一次 parse 时已计数。
    void feed_frame(const BplcFrame& frame);
    /// @brief 面板文本请求(回放/报表):异步,结果经 text_ready 信号回
    /// @details 插件未就绪/不存在时同样排队发 text_ready 带 ERROR 文本,
    ///        面板按钮不悬死。超时(5 s)同理。同 func 连败指数退避
    ///        (见 PluginRuntime::text_failures):退避期内不发 IPC,
    ///        立即回同一 ERROR,不刷屏;成功清退避。
    void request_text(const QString& plugin_id, const QString& func);
    /// @brief 主界面帧选中变化广播(单击/双击)给全部就绪插件
    void notify_frame_selected(qint64 frame_index, bool force_history = false);
    /// @brief 主界面主题/语言:存为当前环境,广播给就绪插件;之后
    ///        ready 的插件在 HelloAck 后自动收到一份
    void set_ui_environment(bool dark, bool english);
    /// @brief 主界面主题切换(保留当前语言;CommConfigDialog 信号直连)
    void notify_theme_changed(bool dark);
    /// @brief 面板重置广播:host 内后端完整重初始化(面板状态清零、
    ///        统计/告警/MSDU 状态归零),与 reset_dissectors 的
    ///        on_dissect_reset 通知分开,MainWindow 两者都调
    void reset_all();
    /// @brief 已就绪插件的面板创建信息快照(重载目录清面板后重建用;
    ///        dirs 非空时只取插件目录位于这些根目录下的)
    QList<PluginLoadedInfo> loaded_plugins(
        const QStringList& dirs = QStringList()) const;
    /// @brief 是否空闲(无在途异步请求、无排队 best-effort 字节;
    ///        自动化测试排空轮询用,host 内部处理进度不可见)
    bool is_idle() const;
    /// @brief 面板喂帧背压丢弃数(测试/诊断用)
    quint64 panel_frame_dropped_count() const {
        return m_panel_frame_dropped.load();
    }

    // ---- 图形(Phase3) ----
    /// @brief 插件是否有图形能力(Hello 上报的后端实际能力,非清单声明;
    ///        旧 host 无 has_graphics 字段按无图形,面板降级 stats)
    bool has_graphics(const QString& plugin_id) const;
    /// @brief 渲染回调:seq 为该请求的序号,ok=false 时 img 为空
    using RenderCallback = std::function<void(quint64 seq, bool ok, const QImage& img)>;
    /// @brief 图形事件 ack 回调:ok=false 表示未得到 ack(超时/断线等)
    using EventCallback = std::function<void(quint64 seq, bool ok, bool needs_redraw)>;
    /// @brief 异步请求渲染(GUI 线程调用,立即返回)。
    /// @param context 回调的上下文对象(GUI 线程对象,必填);它销毁后回调不再执行
    /// @return 请求 seq;0 = 未发出(插件不存在/未就绪/无图形能力),此时回调不会被调用。
    /// @details 回调总是经事件循环排队在 GUI 线程执行(从不在本调用内同步执行),
    ///          恰好一次:响应到达、超时(5 s)、插件停用/断线/停机任一先到。
    quint64 request_render_async(const QString& plugin_id, int w, int h,
                                 QObject* context, RenderCallback cb);
    /// @brief 异步发送图形事件(GUI 线程调用,立即返回)。cb 为空 = 发后不管
    ///        (ack 到达时直接丢弃)。返回值/回调语义同 request_render_async。
    quint64 send_graphics_event_async(const QString& plugin_id,
                                      const GraphicsEvent& e,
                                      QObject* context = nullptr,
                                      EventCallback cb = {});
    /// @brief 当前心跳配置(毫秒;读 config.ini [plugin] 段,改配置无需重启)
    int heartbeat_interval_ms() const;        ///< 活动间隔
    int heartbeat_idle_interval_ms() const;   ///< 空闲间隔
    int heartbeat_timeout_ms() const;         ///< 超时
    /// @brief 该插件已发 Ping 数(测试/诊断用;无此插件返回 0)
    quint64 ping_count(const QString& plugin_id) const;
    /// @brief 当前登记中的异步请求数(全部插件;测试/诊断用)
    int pending_async_requests() const;
    /// @brief 总线入口限流丢弃数(host 来源,IPC 线程入队前;测试/诊断用)
    quint64 bus_ingress_dropped_count() const {
        return m_bus_ingress_dropped.load();
    }
    /// @brief 总线投递背压丢弃数(接收方写缓冲/排队超限;测试/诊断用)
    quint64 bus_delivery_dropped_count() const {
        return m_bus_delivery_dropped.load();
    }
    /// @brief 总线整帧装不下丢弃数(与背压分开计数;测试/诊断用)
    quint64 bus_framefit_dropped_count() const {
        return m_bus_framefit_dropped.load();
    }
    /// @brief 超 IPC 帧上限被流式丢弃的帧数(RenderResponse 等;不断开)
    quint64 oversize_frame_dropped_count() const {
        return m_oversize_frame_dropped.load();
    }
    /// @brief feed 背压丢弃数(排队预留/写缓冲超限;测试/诊断用)
    quint64 feed_dropped_count() const {
        return m_feed_dropped.load();
    }
    /// @brief 未知 MsgType 忽略数(通知类未知类型不停用插件;测试/诊断用)
    quint64 unknown_message_count() const {
        return m_unknown_message.load();
    }
    /// @brief Pong seq 校验失败数(0/超前 seq,不清未应答起点;测试/诊断用)
    quint64 pong_mismatch_count() const {
        return m_pong_mismatch.load();
    }
    /// @brief 渲染响应超尺寸丢弃数(解压炸弹防护;测试/诊断用)
    quint64 render_oversize_count() const {
        return m_render_oversize.load();
    }
    /// @brief 注册图形视图(收 RequestRedraw 时通知重绘)
    void register_graphics_view(const QString& plugin_id,
                                PluginGraphicsView* view);
    void unregister_graphics_view(const QString& plugin_id,
                                  PluginGraphicsView* view);

signals:
    /// @brief 插件状态变化(崩溃/禁用/就绪),UI 可据此提示
    /// @details plugin_id = 身份 manifest.name(2A;不再是 protocol_id,
    ///          纯分析插件无 protocol_id、同 protocol_id 多插件靠 name 区分)
    void plugin_status_changed(const QString& plugin_id, const QString& status);
    /// @brief 收到某插件发往其他插件的总线消息(观察信号;投递已由
    ///        route_plugin_message 在 manager 内完成且只投一次,
    ///        含自寻址——单实例后不再有第二份实例补投)
    void plugin_message_received(const QString& from, const QString& to,
                                 const QString& topic,
                                 const QByteArray& payload);
    /// @brief 插件加载结果(ready 时 ok=true 带面板创建信息;启动/
    ///        握手失败 ok=false 带 error;每个运行时只发一次)
    void plugin_loaded(const PluginLoadedInfo& info);
    /// @brief load_all 启动的插件全部 ready/失败后发(无待定时排队发)
    void load_finished();
    /// @brief 面板统计(host 周期回传 accept/reject)
    void plugin_stats(const QString& plugin_id, qint64 accept, qint64 reject);
    /// @brief 诊断面板告警(host 批量回传)
    void diag_alarms(const QString& plugin_id,
                     const QList<PluginDiagAlarm>& alarms);
    /// @brief 面板文本结果(失败/超时 text 为 "ERROR: ..." 形态)
    void text_ready(const QString& plugin_id, const QString& func,
                    const QString& text);
    /// @brief 插件请求主界面跳转到指定帧(host.jumpToFrame)
    void host_jump_to_frame(qint64 frame_index);
    /// @brief 插件请求主界面弹表格窗口(host.showTable)
    void host_show_table(const QString& title, const QStringList& columns,
                         const QList<QStringList>& rows);
    /// @brief 插件主动请求重绘(RequestRedraw;图形视图另有注册表通知)
    void render_redraw_requested(const QString& plugin_id);

private:
    explicit PluginManager(QObject* parent = nullptr);
    ~PluginManager() override;

    bool start_plugin(const PluginManifest& m);
    /// @brief 按需启动 IPC 线程(GUI 线程调用)
    void ensure_ipc_thread();
    /// @brief 停止 IPC 线程(GUI 线程调用;须先 stop_all 释放 socket)
    void stop_ipc_thread();
    /// @brief 在 IPC 线程上同步执行 fn(调用方阻塞;IPC 线程从不反向阻塞等 GUI)
    void run_on_ipc_blocking(const std::function<void()>& fn);
    // 以下三个只在 IPC 线程运行
    void on_new_connection(PluginRuntime* rt);
    void on_host_ready_read(PluginRuntime* rt);
    void on_host_disconnected(PluginRuntime* rt);
    /// @brief 进程回调:plugin_id 为身份 name 且 rt 须仍是该身份的当前
    ///        运行时(旧进程迟到回调不得撕掉同名新运行时,更不得经
    ///        protocol_id 回退撕到其他插件)
    void on_process_finished(PluginRuntime* rt, const QString& plugin_id, int code);
    void on_process_error(PluginRuntime* rt, const QString& plugin_id);
    /// @brief 停用插件:plugin_id 只认身份 name 精确匹配,禁止
    ///        protocol_id 回退(内部调用方一律传 name)
    void disable_plugin(const QString& plugin_id, const QString& reason);
    /// @brief 停掉单个插件的运行时:从 m_plugins 摘除并退役本体,IPC 线程发
    ///        Shutdown 并释放 socket/server,GUI 线程异步杀 host 进程
    ///        (terminate,2 s 后仍在跑则 kill,收尸后释放 QProcess 对象)。
    ///        调用方:GUI 线程;rt 须仍在 m_plugins 中且未退役。
    ///        本体转入 m_retired,留待管理器析构释放(防在途请求线程 UAF)。
    void shutdown_runtime(PluginRuntime* rt);
    /// @brief 非响应消息处理(GUI 线程;frame 含类型字节)
    void handle_message(const QString& plugin_id, const QByteArray& frame);
    /// @brief 总线路由:信号广播 + host→host 直投(to 非空且 != from)。
    ///        前置条件:host 来源已在 IPC 线程收包点过限流(入 GUI 队列
    ///        之前),本函数不再重复计数。handle_message 在 GUI 线程且
    ///        不持锁,直投经 post_bus_message 排队到 IPC 线程,无 arch
    ///        的锁耦合,故不再多加一跳排队。
    void route_plugin_message(const QString& from, const QString& to,
                              const QString& topic, const QByteArray& payload);
    /// @brief 总线投递本体(不做限流检查):按名找 ready 运行时排队发出。
    ///        route 已在入口计过配额,直投走本函数避免同一条消息在
    ///        route 与 send 两处重复计数(否则 host 来源实际限额减半);
    ///        公开 send_plugin_message 先过限流再调本函数。
    bool deliver_plugin_message(const QString& to_name,
                                const QString& from_name,
                                const QString& topic,
                                const QByteArray& payload);
    /// @brief 直接写 socket(仅 IPC 线程)
    void send_message(PluginRuntime* rt, quint8 type, const QByteArray& payload);
    /// @brief 任意线程发消息:排队到 IPC 线程写 socket(已在 IPC 线程则直接写)
    void post_message(PluginRuntime* rt, quint8 type, const QByteArray& payload);
    /// @brief best-effort 专用发送(feed/PanelFrame):与 post_message
    ///        相同,但多一道背压检查(排队预留 + socket 待写字节超上限
    ///        时丢弃并计入 dropped,不断开、不禁用)。检查在 IPC 线程做。
    void post_best_effort_message(PluginRuntime* rt, quint8 type,
                                 const QByteArray& payload,
                                 std::atomic<quint64>* dropped);
    /// @brief 按清单 + 实际图形能力组装面板创建信息(GUI 线程)
    PluginLoadedInfo make_loaded_info(const PluginManifest& m,
                                      bool has_graphics_actual, bool ok,
                                      const QString& error) const;
    /// @brief 发 plugin_loaded(每运行时一次)并结算 load 待定计数;
    ///        待定归零时发 load_finished(GUI 线程)
    void emit_loaded_once(PluginRuntime* rt, bool ok, const QString& error);
    /// @brief load_all 收尾:无待定运行时则排队发 load_finished
    void maybe_emit_load_finished();
    /// @brief 总线投递专用发送:与 post_feed_message 同款背压检查
    ///        (接收方 socket 待写字节超上限时丢弃该条并计数,不断开、
    ///        不禁用),防不读数据的接收方让主进程写缓冲无界上涨。
    void post_bus_message(PluginRuntime* rt, const QByteArray& payload);
    /// @brief 分配 seq 并登记为等待响应(须在发请求前调用,防响应先到被丢)
    quint64 begin_request(PluginRuntime* rt);
    /// @brief 等 seq 的响应帧(任意非 IPC 线程:条件变量;停用/退役/断线即返回)
    bool wait_response(PluginRuntime* rt, quint64 seq, int timeout_ms,
                       QByteArray* frame);
    /// @brief 唤醒该插件全部等待中的请求(停用/退役时)
    static void wake_waiters(PluginRuntime* rt);
    /// @brief 登记异步请求并发出(GUI 线程);返回 seq,0 = 未发出
    quint64 start_async(PluginRuntime* rt, PluginAsyncRequest::Kind kind,
                        QObject* context,
                        std::function<void(const PluginAsyncResult&)> cb,
                        const std::function<QByteArray(quint64 seq)>& make_payload,
                        quint8 msg_type, bool require_graphics = true,
                        int render_w = 0, int render_h = 0);
    /// @brief 把结果排队投递到 GUI 线程执行回调(任意线程;上下文已销毁则跳过)
    void deliver_async(PluginAsyncRequest req, const PluginAsyncResult& res);
    /// @brief 该插件全部登记中的异步请求以失败结束(任意线程,排队回调)
    void fail_async(PluginRuntime* rt);
    /// @brief 超时扫描(GUI 线程定时器):过期的异步请求丢弃 seq 并以失败回调
    void sweep_async_timeouts();
    /// @brief 按身份 name 精确找运行时(m_plugins 键)
    PluginRuntime* find_runtime(const QString& plugin_name) const;
    /// @brief 身份寻址:name 精确命中优先,否则按 protocol_id 旧式回退
    /// @details 回退防撞串:入参曾是某插件 name(m_seen_names)时只认
    ///          该身份、绝不回退到 protocol_id 相同的其他插件;回退
    ///          候选(运行中+登记清单)须恰好一个,多候选拒绝并告警
    ///          (每入参每类只告警一次),唯一候选回退亦告警提示改传
    ///          name。空串恒不命中。仅供身份类旧式寻址(显示名/能力
    ///          位/图形/文本等);parse、激活通知与内部停用/进程回调
    ///          不得用它选运行时。
    PluginRuntime* find_runtime_any(const QString& plugin_id) const;
    /// @brief 协议寻址:protocol_id → 注册归属者运行时
    /// @details 只认 registration_id 非空且等于自身 name 的归属者;
    ///          无归属者返回空,不回退任一同 protocol_id 运行时。
    PluginRuntime* find_runtime_for_protocol(const QString& protocol_id) const;
    /// @brief 旧式寻址告警节流:同一 key 只 qWarning 一次(任意线程)
    void warn_legacy_once(const QString& key, const QString& msg) const;
    /// @brief 持读锁快照 registration_id(与握手写侧的写锁配对)
    QString registration_id_of(const PluginRuntime* rt) const;
    /// @brief parse 本体:运行时已由调用方按直调/精确语义选定
    bool parse_via_runtime(PluginRuntime* rt, const BplcFrame& frame,
                           MsduState& msdu, const ParseFilter& filter,
                           ParseResult* result,
                           const DisplayContext& display, bool probe);
    /// @brief 把入参(name 或旧式 protocol_id)解析为身份 name
    /// @details 精确 name(含已停用但本会话见过的 name)直接返回入参;
    ///          旧式回退候选恰好一个才返回其 name 并告警,多候选拒绝
    ///          并告警;未知回空。规则同 find_runtime_any。
    QString identity_for(const QString& plugin_id,
                         bool* ambiguous = nullptr) const;
    /// @brief 清理已卸载插件的登记(清单目录已不存在):摘 m_known_manifests
    ///        与 m_not_loaded,使 plugin_needs_restart 不再报真、restart_all
    ///        不再尝试重启它(卸载只删目录,不经管理器注销)
    void prune_uninstalled();
    void check_heartbeats();
    /// @brief 扫描目录得到去重后的清单列表(canonical 目录去重 + name 去重)
    /// @details load_all / restart_all 共用:两者都必须以磁盘为准,
    ///          只遍历 m_known_manifests 会漏掉新装/新拷贝进来的插件。
    QList<PluginManifest> scan_manifests(
        const QString& plugins_dir,
        QList<PluginLoadedInfo>* failures = nullptr);
    /// @brief 扫描多个目录得到去重后的清单列表(同上,多目录版)
    /// @details 各目录按序扫描;同一 name 出现在多个目录时以后面的为准
    ///          (与 load_all(const QStringList&) 一致);同 protocol_id
    ///          不同 name 共存。failures 非空时收集无效清单/不支持
    ///          runtime 的子目录(供 load_all 发 plugin_loaded 失败,
    ///          plugin_id=目录名,与原进程内引擎口径一致)。
    QList<PluginManifest> scan_manifests_all(
        const QStringList& plugins_dirs,
        QList<PluginLoadedInfo>* failures = nullptr);

    mutable QReadWriteLock m_plugins_lock;    ///< 保护 m_plugins 与 m_known_manifests(GUI 增删,worker 查找)
    QMap<QString, PluginRuntime*> m_plugins;  ///< key: 身份 manifest.name
    QMap<QString, PluginManifest> m_known_manifests;  ///< name → 清单(供 restart_plugin 重建;start_plugin 成功时登记)
    QSet<QString> m_not_loaded;  ///< 未加载的插件 name(崩溃/超时/握手失败后;仅 GUI 线程读写,ready/start 时清除)
    QSet<QString> m_seen_names;  ///< 本会话见过的插件 name(load/start 登记,持 m_plugins_lock):旧式回退防撞串,曾是 name 的入参不回退 protocol_id
    mutable QMutex m_legacy_warn_mutex;  ///< 保护 m_legacy_warned
    mutable QSet<QString> m_legacy_warned;  ///< 已告警的旧式寻址 key(节流)
    QStringList m_plugins_dirs;     ///< load_all 累积的插件根目录并集(restart_all 重扫用)
    mutable QMutex m_active_parser_mutex;  ///< 保护 m_active_parser_name
    QString m_active_parser_name;   ///< 生效外置解析器身份 name(空=内置/无);其帧已走 ParseRequest,feed_frame 不再发 PanelFrame
    std::atomic<quint64> m_socket_seq{0};  ///< socket 名序号:每次 start_plugin 递增,重启窗口内新旧不撞名
    QList<PluginRuntime*> m_retired;  ///< stop_all 退役的运行时本体:重对象
                                      ///< (进程/socket)已在 stop_all 内释放,
                                      ///< 本体留置此处待管理器析构统一 delete,
                                      ///< 保证迟到的请求线程手中的指针永不悬空
    QMap<QString, QList<PluginGraphicsView*>> m_graphics_views;  ///< key: 身份 name(注册时解析;未加载时保留入参,RequestRedraw 时仅当该 protocol_id 候选唯一才双查)
    QTimer m_async_timer;            ///< 异步请求超时扫描(GUI 线程;有登记时才运行)
    QTimer m_hb_timer;               ///< 心跳定时器(GUI 线程;Ping 经 post_message 排队)
    /// @brief 心跳参数:启动时读一次配置,之后不再每轮重读
    /// @details 旧实现每轮 tick 都调 appcfg::plugin_heartbeat_*(),那是三次
    ///          QSettings 读盘 + 字符串解析,5 s 一次的心跳里纯属浪费;
    ///          而且配置在运行中被改会让超时窗口在飞行中变化,难以复现。
    int m_hb_interval_ms = 5000;
    int m_hb_idle_ms = 30000;
    int m_hb_timeout_ms = 15000;
    plugin_ipc::PluginMessageRateLimiter m_bus_limiter;  ///< 总线防灌:512 KiB/条 + 100 条/秒/发送方(IPC/GUI 线程共用,内部加锁)
    std::atomic<quint64> m_bus_ingress_dropped{0};   ///< 入口限流丢弃数(诊断)
    std::atomic<quint64> m_bus_delivery_dropped{0};  ///< 投递背压丢弃数(诊断)
    std::atomic<quint64> m_bus_framefit_dropped{0};  ///< 整帧装不下丢弃数(诊断)
    std::atomic<quint64> m_oversize_frame_dropped{0};  ///< 超帧上限丢弃数(诊断)
    std::atomic<quint64> m_feed_dropped{0};  ///< feed 背压丢弃数(诊断)
    std::atomic<quint64> m_panel_frame_dropped{0};  ///< 面板喂帧背压丢弃数(诊断)
    bool m_ui_dark = true;      ///< 当前界面主题(缺省深色,与后端缺省一致;仅 GUI)
    bool m_ui_english = false;  ///< 当前界面语言(缺省中文;仅 GUI)
    std::atomic<quint64> m_unknown_message{0};  ///< 未知 MsgType 忽略数(诊断)
    std::atomic<quint64> m_pong_mismatch{0};  ///< Pong seq 校验失败数(诊断)
    std::atomic<quint64> m_render_oversize{0};  ///< 渲染响应超尺寸丢弃数(诊断)
    std::atomic<qint64> m_bus_delivery_warn_ms{0};   ///< 投递丢弃告警节流时刻
    QThread* m_ipc_thread = nullptr;  ///< "PluginIpc" 线程
    QObject* m_ipc_ctx = nullptr;     ///< 住在 IPC 线程的上下文对象:server 的父对象、
                                      ///< 排队调用/信号连接的接收方
    bool m_quit_hooked = false;       ///< 已挂接 aboutToQuit 收尾
};

#endif // BPLC_PLUGIN_MANAGER_H
