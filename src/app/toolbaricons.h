/// @file toolbaricons.h
/// @brief 主窗口工具栏/菜单栏彩色多色字体图标(分层叠色绘制 Material Icons 字形)
/// @details 图标字体:Material Icons Regular 1.017(Google,Apache-2.0),
///          子集化后随仓嵌入资源(见 iconfont/LICENSE-MaterialIcons.txt 与
///          iconfont/README.md,含上游版本/校验和/码点表)。每个图标由
///          2-3 层同/不同字形叠色(缩放/偏移/裁剪)生成 QIcon,含
///          Normal/Active/Selected/Disabled 与 On/Off 状态及多倍图;
///          多色为固定配色,深/浅主题切换无需重刷,禁用态转灰。
#ifndef BPLC_TOOLBARICONS_H
#define BPLC_TOOLBARICONS_H

#include <QIcon>
#include <QPixmap>
#include <QString>

/// @brief 图标枚举(主工具栏按钮、菜单栏菜单/动作与拓扑窗口布局选择共用)
enum class ToolbarIcon {
    Start,     ///< 开始:绿圆 + 白三角
    Stop,      ///< 停止:红方块 + 白方块
    Pause,     ///< 暂停:琥珀方块 + 白双杠(选中态带琥珀描边底)
    Clear,     ///< 清空:橙盖 + 红桶身
    Export,    ///< 导出:青箭头 + 蓝托盘
    Settings,  ///< 设置:紫齿轮 + 琥珀轴心
    Topology,  ///< 拓扑:蓝连线 + 绿/橙/蓝节点
    AutoFit,   ///< 自动列宽:橙/青/蓝三列
    Apply,     ///< 应用:绿圆 + 白勾
    Goto,      ///< 跳转:紫回转箭头 + 橙三角
    Update,    ///< 更新:青/蓝双弧
    StarLayout,///< 星形布局:蓝 hub 连线 + 橙中心 + 绿/青节点(拓扑窗口布局选择)
    Install,   ///< 安装:蓝圆 + 白勾(插件市场)
    Uninstall, ///< 卸载:紫盖 + 红桶身(插件市场)
    Reload,    ///< 重加载:紫/青双弧(插件市场)
    Refresh,   ///< 刷新:绿回转箭头 + 青三角(插件市场)
    InstallFile,///< 从文件安装:琥珀箭头 + 紫托盘(插件市场/浏览)
    Close,     ///< 关闭:玫红圆 + 白斜双杠成叉(插件市场)
    Save,      ///< 保存:紫圆 + 白勾(插件市场设置)
    Readme,    ///< 说明页签:紫/青/绿三柱(插件市场)
    EnvVar,    ///< 环境变量页签:青/蓝/橙三列(插件市场)
    CaptureMenu,  ///< 捕获菜单:青/绿/橙信号波
    AnalyzeMenu,  ///< 分析菜单:紫/天蓝/绿分析图
    ToolsMenu,    ///< 工具菜单:琥珀/橙扳手
    McpMenu,      ///< MCP 菜单:天蓝/紫/玫红机器人
    HelpMenu,     ///< 帮助菜单:天蓝/蓝问号圆 + 琥珀点
    PluginMenu,   ///< 插件菜单:绿/青/蓝拼图块
    Timeline,     ///< 信道时间轴:青/蓝/紫折线节点
    ScopeDetached,///< 示波器独立展开:蓝窗框 + 天蓝外链箭头
    FrameWrap,    ///< 报文封装:琥珀/橙/玫红折行箭头
    McpAdmin,     ///< MCP 管理页:紫/天蓝盾牌齿轮 + 琥珀芯
    CopyPrompt,   ///< 复制提示词:紫/天蓝双页
    About,        ///< 关于:青/蓝信息圆 + 琥珀点
    PluginDir,    ///< 插件目录:琥珀/橙打开的文件夹
    PluginMarket, ///< 插件市场:玫红棚顶 + 琥珀店面
    PluginPanel,  ///< 显示插件面板:紫/青/蓝侧栏窗
};

namespace toolbar_icons {

/// @brief 图标字体是否已成功加载(资源缺失/损坏时为 false,图标为空)
bool font_loaded();

/// @brief 已加载的图标字体族名(未加载时为空串)
QString font_family();

/// @brief 取某枚举的彩色多色 QIcon(进程内缓存,主题切换不重建)
QIcon icon(ToolbarIcon which);

/// @brief 按指定像素尺寸/模式/状态渲染单张图(探针与截图核对用)
QPixmap render(ToolbarIcon which, int size,
               QIcon::Mode mode = QIcon::Normal,
               QIcon::State state = QIcon::Off);

}  // namespace toolbar_icons

#endif  // BPLC_TOOLBARICONS_H
