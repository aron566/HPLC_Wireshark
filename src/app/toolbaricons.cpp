/// @file toolbaricons.cpp
/// @brief 彩色多色字体图标实现:嵌入子集字体 + 分层叠色绘制
/// @details 码点表(Material Icons Regular 1.017,Apache-2.0,子集仅含下表):
///            pause U+E034 / play_arrow U+E037 / play_circle_filled U+E038
///            replay U+E042 / stop U+E047 / content_copy U+E14D(复制提示词)
///            wrap_text U+E25B(报文封装) / bar_chart U+E26B(说明页签三柱)
///            file_upload U+E2C6 / folder_open U+E2C8(插件目录)
///            lens U+E3FA / sensors U+E51E(捕获菜单) / check U+E5CA
///            sync U+E627 / share U+E80D / check_circle U+E86C
///            build U+E869(工具菜单) / delete U+E872
///            extension U+E87B(插件菜单) / help U+E887(帮助菜单)
///            info U+E88E(关于) / open_in_new U+E89E(示波器独立展开)
///            settings U+E8B8 / view_column U+E8EC
///            timeline U+E922(信道时间轴) / hub U+E9F4(星形布局)
///            storefront U+EA12(插件市场)
///            admin_panel_settings U+EF3D(MCP 管理页)
///            analytics U+EF3E(分析菜单) / smart_toy U+F06C(MCP 菜单)
///            view_sidebar U+F114(显示插件面板)
///          配色为彩色扁平色块(绿/红/琥珀/蓝/紫/青/橙),深浅底均成立;
///          图标本体不随主题变色,仅禁用态转灰、选中(On)态加琥珀描边底。
#include "toolbaricons.h"

#include <QFont>
#include <QFontDatabase>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QPainterPath>

namespace {

// ---- 字形码点(见文件头码点表) ----
constexpr ushort kPause = 0xE034;
constexpr ushort kPlayArrow = 0xE037;
constexpr ushort kPlayCircle = 0xE038;
constexpr ushort kReplay = 0xE042;
constexpr ushort kStop = 0xE047;
constexpr ushort kContentCopy = 0xE14D;
constexpr ushort kWrapText = 0xE25B;
constexpr ushort kBarChart = 0xE26B;
constexpr ushort kFileUpload = 0xE2C6;
constexpr ushort kFolderOpen = 0xE2C8;
constexpr ushort kLens = 0xE3FA;
constexpr ushort kSensors = 0xE51E;
constexpr ushort kCheck = 0xE5CA;
constexpr ushort kSync = 0xE627;
constexpr ushort kShare = 0xE80D;
constexpr ushort kCheckCircle = 0xE86C;  // 备用未用(镂空勾与 check 错位)
constexpr ushort kBuild = 0xE869;
constexpr ushort kDelete = 0xE872;
constexpr ushort kExtension = 0xE87B;
constexpr ushort kHelp = 0xE887;
constexpr ushort kInfo = 0xE88E;
constexpr ushort kOpenInNew = 0xE89E;
constexpr ushort kSettings = 0xE8B8;
constexpr ushort kViewColumn = 0xE8EC;
constexpr ushort kTimeline = 0xE922;
constexpr ushort kHub = 0xE9F4;
constexpr ushort kStorefront = 0xEA12;
constexpr ushort kAdminPanel = 0xEF3D;
constexpr ushort kAnalytics = 0xEF3E;
constexpr ushort kSmartToy = 0xF06C;
constexpr ushort kViewSidebar = 0xF114;

// ---- 扁平色块配色(固定多色,主题切换不重刷) ----
const QColor kGreen(0x22, 0xC5, 0x5E);
const QColor kRed(0xEF, 0x44, 0x44);
const QColor kAmber(0xF5, 0x9E, 0x0B);
const QColor kOrange(0xF9, 0x73, 0x16);
const QColor kRose(0xF4, 0x3F, 0x5E);
const QColor kRoseDark(0xBE, 0x12, 0x3C);
const QColor kBlue(0x25, 0x63, 0xEB);
const QColor kSky(0x0E, 0xA5, 0xE9);
const QColor kCyan(0x06, 0xB6, 0xD4);
const QColor kTeal(0x14, 0xB8, 0xA6);
const QColor kPurple(0x8B, 0x5C, 0xF6);
const QColor kWhite(0xFF, 0xFF, 0xFF);

/// @brief 图标字体族名(首次调用时从资源加载;失败返回空串)
QString load_font_family() {
    static QString family;
    if (!family.isEmpty()) return family;
    const int id = QFontDatabase::addApplicationFont(
        QStringLiteral(":/toolbar-icons/material-icons-subset.ttf"));
    if (id < 0) {
        // 失败不缓存:下次调用重试(资源后注册等场景可自愈),并打日志
        qWarning("toolbar icons: failed to load embedded icon font");
        return QString();
    }
    const QStringList families = QFontDatabase::applicationFontFamilies(id);
    if (families.isEmpty()) {
        qWarning("toolbar icons: embedded icon font has no family");
        return QString();
    }
    family = families.first();
    return family;
}

/// @brief 一层字形:码点 + 颜色 + 缩放/偏移(相对画布边长)+ 可选裁剪带
struct Layer {
    ushort glyph;
    QColor color;
    qreal scale = 1.0;   ///< 字形 em 框相对画布的缩放
    qreal dx = 0.0;      ///< 中心偏移(画布边长比例,右为正)
    qreal dy = 0.0;      ///< 中心偏移(画布边长比例,下为正)
    QRectF clip{};       ///< 裁剪带(画布比例坐标);空=不裁剪
    qreal rotate = 0.0;  ///< 旋转角度(度,关闭图标斜双杠成叉用)
};

/// @brief 画一层字形(字体绘制,非位图贴图)
void draw_layer(QPainter& p, const QString& family, int size, const Layer& layer) {
    p.save();
    if (!layer.clip.isEmpty()) {
        p.setClipRect(QRectF(layer.clip.x() * size, layer.clip.y() * size,
                             layer.clip.width() * size, layer.clip.height() * size));
    }
    p.translate(size / 2.0 + layer.dx * size, size / 2.0 + layer.dy * size);
    if (layer.rotate != 0.0) p.rotate(layer.rotate);
    p.scale(layer.scale, layer.scale);
    QFont font(family);
    font.setPixelSize(size);
    font.setHintingPreference(QFont::PreferNoHinting);  // 图标字形不做文本微调
    p.setFont(font);
    p.setPen(layer.color);
    // Material Icons 的 em 框即 24 网格(ascent=upm,descent=0),居中绘制
    // 后字形视觉框与画布比例固定,各层缩放/偏移由此可预测。
    p.drawText(QRectF(-size / 2.0, -size / 2.0, size, size),
               Qt::AlignCenter, QString(QChar(layer.glyph)));
    p.restore();
}

/// @brief 某枚举的叠色层表(每图标 2-3 色)
QList<Layer> layers_of(ToolbarIcon which) {
    switch (which) {
    case ToolbarIcon::Start:
        return {{kPlayCircle, kGreen, 1.08},
                {kPlayArrow, kWhite, 0.80, -0.03, 0.0}};
    case ToolbarIcon::Stop:
        return {{kStop, kRed, 1.55},
                {kStop, kWhite, 0.62}};
    case ToolbarIcon::Pause:
        return {{kStop, kAmber, 1.55},
                {kPause, kWhite, 0.85}};
    case ToolbarIcon::Clear:
        // 桶身玫红为底,上带裁橙色盖,下带裁深玫红收尾
        return {{kDelete, kRose, 1.05},
                {kDelete, kOrange, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.30)},
                {kDelete, kRoseDark, 1.05, 0.0, 0.0, QRectF(0.0, 0.78, 1.0, 0.22)}};
    case ToolbarIcon::Export:
        // 托盘蓝为底,上部裁青色箭头
        return {{kFileUpload, kBlue, 1.05},
                {kFileUpload, kSky, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.72)}};
    case ToolbarIcon::Settings:
        return {{kSettings, kPurple, 1.05},
                {kLens, kAmber, 0.32}};
    case ToolbarIcon::Topology:
        // share 连线蓝为底,三节点覆色圆 + 白芯(节点中心为字形网格坐标)
        return {{kShare, kBlue, 1.02},
                {kLens, kOrange, 0.32, -0.25, 0.0},
                {kLens, kGreen, 0.32, 0.25, -0.29},
                {kLens, kSky, 0.32, 0.25, 0.29},
                {kLens, kWhite, 0.13, -0.25, 0.0},
                {kLens, kWhite, 0.13, 0.25, -0.29},
                {kLens, kWhite, 0.13, 0.25, 0.29}};
    case ToolbarIcon::AutoFit:
        // view_column 三列按竖带裁橙/青/蓝
        return {{kViewColumn, kOrange, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kViewColumn, kCyan, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kViewColumn, kBlue, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::Apply:
        return {{kLens, kGreen, 1.08},
                {kCheck, kWhite, 0.72, 0.0, 0.02}};
    case ToolbarIcon::Goto:
        return {{kReplay, kPurple, 1.02, -0.03, 0.02},
                {kPlayArrow, kOrange, 0.34, 0.21, -0.30}};
    case ToolbarIcon::StarLayout:
        // hub 星形连线蓝为底,中心覆橙圆,四周节点覆绿/青圆(节点中心为字形网格坐标)
        return {{kHub, kBlue, 1.02},
                {kLens, kOrange, 0.34},
                {kLens, kGreen, 0.26, 0.0, -0.33},
                {kLens, kSky, 0.26, -0.33, 0.19},
                {kLens, kSky, 0.26, 0.33, 0.19},
                {kLens, kWhite, 0.14}};
    case ToolbarIcon::Update:
        // sync 双弧:青为底,下半裁蓝色
        return {{kSync, kCyan, 1.05},
                {kSync, kBlue, 1.05, 0.0, 0.0, QRectF(0.0, 0.52, 1.0, 0.48)}};
    case ToolbarIcon::Install:
        return {{kLens, kBlue, 1.08},
                {kCheck, kWhite, 0.72, 0.0, 0.02}};
    case ToolbarIcon::Uninstall:
        return {{kDelete, kRed, 1.05},
                {kDelete, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.30)}};
    case ToolbarIcon::Reload:
        return {{kSync, kPurple, 1.05},
                {kSync, kCyan, 1.05, 0.0, 0.0, QRectF(0.0, 0.52, 1.0, 0.48)}};
    case ToolbarIcon::Refresh:
        return {{kReplay, kGreen, 1.02, -0.03, 0.02},
                {kPlayArrow, kSky, 0.34, 0.21, -0.30}};
    case ToolbarIcon::InstallFile:
        return {{kFileUpload, kPurple, 1.05},
                {kFileUpload, kAmber, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.72)}};
    case ToolbarIcon::Close:
        // pause 双杠旋转 45 度成叉,玫红圆底
        return {{kLens, kRose, 1.08},
                {kPause, kWhite, 0.78, 0.0, 0.0, QRectF(), 45.0}};
    case ToolbarIcon::Save:
        return {{kLens, kPurple, 1.08},
                {kCheck, kWhite, 0.72, 0.0, 0.02}};
    case ToolbarIcon::Readme:
        return {{kBarChart, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kBarChart, kSky, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kBarChart, kGreen, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::EnvVar:
        return {{kViewColumn, kCyan, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kViewColumn, kBlue, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kViewColumn, kOrange, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::CaptureMenu:
        // sensors 信号波按竖带裁青/绿/橙,中心点落绿带
        return {{kSensors, kCyan, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kSensors, kGreen, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kSensors, kOrange, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::AnalyzeMenu:
        return {{kAnalytics, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kAnalytics, kSky, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kAnalytics, kGreen, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::ToolsMenu:
        // 扳手斜置:上半琥珀、下半橙,斜柄两端分色
        return {{kBuild, kAmber, 1.05},
                {kBuild, kOrange, 1.05, 0.0, 0.0, QRectF(0.0, 0.55, 1.0, 0.45)}};
    case ToolbarIcon::McpMenu:
        return {{kSmartToy, kSky, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kSmartToy, kPurple, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kSmartToy, kRose, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::HelpMenu:
        // 问号圆左右分天蓝/蓝,问号下点覆琥珀圆
        return {{kHelp, kSky, 1.08, 0.0, 0.0, QRectF(0.0, 0.0, 0.5, 1.0)},
                {kHelp, kBlue, 1.08, 0.0, 0.0, QRectF(0.5, 0.0, 0.5, 1.0)},
                {kLens, kAmber, 0.18, 0.0, 0.27}};
    case ToolbarIcon::PluginMenu:
        return {{kExtension, kGreen, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kExtension, kTeal, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kExtension, kBlue, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::Timeline:
        return {{kTimeline, kCyan, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kTimeline, kBlue, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kTimeline, kPurple, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::ScopeDetached:
        // 窗框蓝为底,右上外链箭头区裁天蓝
        return {{kOpenInNew, kBlue, 1.05},
                {kOpenInNew, kSky, 1.05, 0.0, 0.0, QRectF(0.45, 0.0, 0.55, 0.55)}};
    case ToolbarIcon::FrameWrap:
        return {{kWrapText, kAmber, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.34, 1.0)},
                {kWrapText, kOrange, 1.05, 0.0, 0.0, QRectF(0.34, 0.0, 0.32, 1.0)},
                {kWrapText, kRose, 1.05, 0.0, 0.0, QRectF(0.66, 0.0, 0.34, 1.0)}};
    case ToolbarIcon::McpAdmin:
        // 盾牌齿轮左右分紫/天蓝,齿轮芯覆琥珀圆
        return {{kAdminPanel, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.5, 1.0)},
                {kAdminPanel, kSky, 1.05, 0.0, 0.0, QRectF(0.5, 0.0, 0.5, 1.0)},
                {kLens, kAmber, 0.20}};
    case ToolbarIcon::CopyPrompt:
        // 双页:上部后页裁紫,前页天蓝
        return {{kContentCopy, kSky, 1.05},
                {kContentCopy, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.42)}};
    case ToolbarIcon::About:
        // 信息圆左右分青/蓝,i 上点覆琥珀圆
        return {{kInfo, kTeal, 1.08, 0.0, 0.0, QRectF(0.0, 0.0, 0.5, 1.0)},
                {kInfo, kBlue, 1.08, 0.0, 0.0, QRectF(0.5, 0.0, 0.5, 1.0)},
                {kLens, kAmber, 0.18, 0.0, -0.24}};
    case ToolbarIcon::PluginDir:
        // 文件夹上盖琥珀,下部前盖裁橙
        return {{kFolderOpen, kAmber, 1.05},
                {kFolderOpen, kOrange, 1.05, 0.0, 0.0, QRectF(0.0, 0.55, 1.0, 0.45)}};
    case ToolbarIcon::PluginMarket:
        // 店面棚顶裁玫红,下部店身琥珀
        return {{kStorefront, kAmber, 1.05},
                {kStorefront, kRose, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 1.0, 0.48)}};
    case ToolbarIcon::PluginPanel:
        return {{kViewSidebar, kPurple, 1.05, 0.0, 0.0, QRectF(0.0, 0.0, 0.36, 1.0)},
                {kViewSidebar, kCyan, 1.05, 0.0, 0.0, QRectF(0.36, 0.0, 0.32, 1.0)},
                {kViewSidebar, kBlue, 1.05, 0.0, 0.0, QRectF(0.68, 0.0, 0.32, 1.0)}};
    }
    return {};
}

/// @brief 渲染正常态单图(On 态加琥珀描边圆角底,呼应暂停选中样式)
QPixmap render_normal(ToolbarIcon which, int size, bool on) {
    const QString family = load_font_family();
    QImage image(size, size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    if (family.isEmpty()) {
        // 字体不可用兜底:彩色圆角方块,不留全透明空白
        QPainter fp(&image);
        fp.setRenderHint(QPainter::Antialiasing);
        fp.setPen(Qt::NoPen);
        fp.setBrush(kBlue);
        fp.drawRoundedRect(QRectF(size * 0.12, size * 0.12,
                                  size * 0.76, size * 0.76),
                           size * 0.18, size * 0.18);
        fp.end();
        return QPixmap::fromImage(image);
    }
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    if (on) {
        QPainterPath bg;
        const qreal inset = qMax(0.5, size * 0.03);
        bg.addRoundedRect(QRectF(inset, inset, size - 2 * inset, size - 2 * inset),
                          size * 0.18, size * 0.18);
        p.fillPath(bg, QColor(0xF5, 0x9E, 0x0B, 46));  // 琥珀淡底
        p.setPen(QPen(kAmber, qMax(1.0, size * 0.06)));
        p.drawPath(bg);
    }
    if (on) {  // 字形内缩,描边底与本体之间留间隙
        p.translate(size / 2.0, size / 2.0);
        p.scale(0.78, 0.78);
        p.translate(-size / 2.0, -size / 2.0);
    }
    for (const Layer& layer : layers_of(which))
        draw_layer(p, family, size, layer);
    p.end();
    return QPixmap::fromImage(image);
}

/// @brief 禁用态:正常图转灰并降透明度(深浅底上均可辨为禁用)
QPixmap render_disabled(ToolbarIcon which, int size, bool on) {
    QImage image = render_normal(which, size, on).toImage()
                       .convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < image.height(); ++y) {
        QRgb* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const int a = qAlpha(line[x]);
            if (a == 0) continue;
            const int gray = qGray(line[x]);
            line[x] = qRgba(gray, gray, gray, a * 55 / 100);
        }
    }
    return QPixmap::fromImage(image);
}

}  // namespace

namespace toolbar_icons {

bool font_loaded() { return !load_font_family().isEmpty(); }

QString font_family() { return load_font_family(); }

QPixmap render(ToolbarIcon which, int size, QIcon::Mode mode, QIcon::State state) {
    if (size <= 0) return QPixmap();
    const bool on = (state == QIcon::On);
    if (mode == QIcon::Disabled) return render_disabled(which, size, on);
    return render_normal(which, size, on);
}

QIcon icon(ToolbarIcon which) {
    static QHash<int, QIcon> cache;
    const auto it = cache.constFind(int(which));
    if (it != cache.constEnd()) return it.value();
    QIcon result;
    // 多倍图:16 为工具栏基准,20/24/32/48/64 供高清缩放直接取图
    for (const int size : {16, 20, 24, 32, 48, 64}) {
        result.addPixmap(render(which, size, QIcon::Normal, QIcon::Off),
                         QIcon::Normal, QIcon::Off);
        result.addPixmap(render(which, size, QIcon::Normal, QIcon::On),
                         QIcon::Normal, QIcon::On);
        result.addPixmap(render(which, size, QIcon::Active, QIcon::Off),
                         QIcon::Active, QIcon::Off);
        result.addPixmap(render(which, size, QIcon::Active, QIcon::On),
                         QIcon::Active, QIcon::On);
        result.addPixmap(render(which, size, QIcon::Selected, QIcon::On),
                         QIcon::Selected, QIcon::On);
        result.addPixmap(render(which, size, QIcon::Disabled, QIcon::Off),
                         QIcon::Disabled, QIcon::Off);
        result.addPixmap(render(which, size, QIcon::Disabled, QIcon::On),
                         QIcon::Disabled, QIcon::On);
    }
    if (font_loaded()) cache.insert(int(which), result);  // 失败兜底图不缓存
    return result;
}

}  // namespace toolbar_icons
