/// @file exportservice.h
/// @brief 帧列表导出服务:选择导出格式/路径 + 工作线程流式写文件
/// @details 三种格式:回放 bin / 裸 hex 文本 / CSV 表格。导出在工作线程按
///          PacketListModel 快照流式写出,不阻塞界面;导出期间 is_exporting()
///          为真,调用方须暂停向模型 append(保证快照一致且线程安全)。
#ifndef BPLC_EXPORTSERVICE_H
#define BPLC_EXPORTSERVICE_H

#include <QDateTime>
#include <QObject>
#include <QString>

class QWidget;
class PacketListModel;
struct PacketEntry;

/// @brief CSV 单元格转义(含逗号/引号/换行时双引号包裹,内部引号翻倍)
QString csv_escape_cell(const QString& s);
/// @brief 完整字段树缩进文本(与界面协议树同构建器,含 MPDU 头;超长截断标注)
QString field_tree_text(const PacketEntry& e);
/// @brief ZIP 内层条目名:外层名已带目标后缀(x.bin.zip)不重复追加
QString zip_inner_entry_name(const QString& zip_path, const QString& ext);
/// @brief 导出默认文件名前缀:协议注册 id("GW_2026"/"gw_2026"/"NW_2021")→ 大写去下划线
///        缩写("GW2026"/"NW2021");空或全非字母数字时回退 "BPLC"(旧默认名)
QString export_name_prefix(const QString& protocol_id);
/// @brief 导出默认文件名(不含后缀):<协议名>_yyyy_MM_dd__HH_mm_ss
/// @details 年月日、时分秒各自用单下划线,两段之间用双下划线,肉眼一眼分得开
///          日期和时间,如 GW2026_2026_12_23__15_12_23。
QString export_default_name(const QString& protocol_id, const QDateTime& now);

class ExportService : public QObject {
    Q_OBJECT
public:
    explicit ExportService(QObject* parent = nullptr);

    /// @brief 导出中(工作线程尚未结束)
    bool is_exporting() const { return m_exporting; }

    /// @brief 弹出保存对话框并启动后台导出
    /// @param dialog_parent 保存对话框父窗口
    /// @param model         数据来源(取导出快照;导出期间不得 append)
    /// @param protocol_id   当前协议注册 id,默认文件名前缀由它决定(见 export_name_prefix)
    void export_model(QWidget* dialog_parent, PacketListModel* model,
                      const QString& protocol_id);

signals:
    /// @brief 导出进度/结果文案(状态栏左侧显示)
    void status_changed(const QString& text);

private:
    bool m_exporting = false;   ///< 导出中(调用方暂停 append 进模型)
};

#endif  // BPLC_EXPORTSERVICE_H
