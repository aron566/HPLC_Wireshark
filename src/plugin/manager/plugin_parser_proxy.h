/// @file plugin_parser_proxy.h
/// @brief PluginParserProxy:主程序内的 IProtocolParser 实现,转发到插件进程
/// @details 让插件解析器对 FrameDispatcher 完全透明:调用方看到的仍是
///          IProtocolParser,实际经 PluginManager 走 IPC 到 bplc-plugin-host。
#ifndef BPLC_PLUGIN_PARSER_PROXY_H
#define BPLC_PLUGIN_PARSER_PROXY_H

#include <QString>
#include <memory>

#include "iprotocolparser.h"

/// @brief 插件不可用(未就绪/崩溃/超时/注销)时代理拒收的统一原因文案
/// @details 与插件正常拒帧(accept=false + 插件自带原因)区分:导出重剖
///          会话据此熔断,不再逐帧等超时;改文案须同步该判定。
inline constexpr const char* kPluginUnavailableReason = "plugin unavailable";

/// @brief 插件解析器代理(绑定注册归属)
/// @details 代理同时带 protocol_id 与 registration_id(注册归属):
///          parse 只落到该归属者,归属失效/易主后拒帧,绝不以同
///          protocol_id 的其他插件顶替。registration_id 为空的代理
///          一律拒帧(fail-closed)。
class PluginParserProxy : public IProtocolParser {
public:
    PluginParserProxy(const QString& protocol_id,
                      const QString& registration_id);
    ~PluginParserProxy() override = default;

    ProtocolVariant variant() const override;
    /// @brief 显示上下文存下,随 ParseRequest.display_context 过线给插件
    void set_display_context(const DisplayContext& ctx) override {
        m_display = ctx;
    }
    /// @brief 探针模式(导出重剖):超时/协议错误不禁用插件、不触发停采集
    void set_probe_mode(bool probe) override { m_probe = probe; }
    ParseResult parse(const BplcFrame& in, MsduState& msdu,
                      const ParseFilter& f) override;

    /// @brief 所属插件协议 id
    QString protocol_id() const { return m_protocol_id; }
    /// @brief 绑定的注册归属 id(空 = 未绑定,parse 一律拒帧)
    QString registration_id() const { return m_registration_id; }

private:
    QString m_protocol_id;
    QString m_registration_id;  ///< 绑定归属:parse 精确寻址用
    DisplayContext m_display;  ///< 分发器 parse 前填,透传给插件
    bool m_probe = false;      ///< 探针模式:失败只降级,不禁用插件(见 IProtocolParser)
    // 无内置回退成员:插件失效即拒收并由 MainWindow 停采集(用户
    // 2026-12-19 定),不静默换内置解析器续跑。
};

/// @brief 创建绑定归属的插件解析器代理
/// @details 指定归属的外置解析器未就绪时返回 nullptr,不以同
///          protocol_id 的其他插件顶替。
std::unique_ptr<IProtocolParser> make_plugin_parser(
    const QString& protocol_id, const QString& registration_id);
/// @brief 创建插件解析器代理(绑定调用时刻的注册归属者)
/// @details 直调语义:按注册表当前归属绑定,此后归属失效/易主时代理
///          拒帧,不跟随新归属者。无归属者(未注册/面板插件)返回
///          nullptr。
std::unique_ptr<IProtocolParser> make_plugin_parser(const QString& protocol_id);

#endif // BPLC_PLUGIN_PARSER_PROXY_H
