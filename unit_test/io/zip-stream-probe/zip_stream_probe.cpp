/// @file zip_stream_probe.cpp
/// @brief ZIP 流式导出/导入 + CSV 字段树列探针
/// @details 覆盖:zip 写读往返(大块流式)、条目名嗅探、zip-slip 条目拒绝、
///          解压量上限、ReaderWorker 经工厂透明导入 .zip 回放、
///          CSV 树格转义后按 RFC4180 解析回读一致、字段树文本含 MPDU 头。
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QStandardItemModel>
#include <QTemporaryDir>

#include "exportservice.h"
#include "selection_stats.h"
#include "pending_queue.h"
#include "i18n.h"
#include "serialreader.h"
#include "zip_stream.h"
#include "miniz.h"
#include "miniz_zip.h"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond, name)                                              \
    do {                                                               \
        if (cond) { ++g_pass; }                                        \
        else { ++g_fail; qWarning("FAIL: %s", name); }                 \
    } while (0)

// RFC4180 单行解析(支持引号内换行/逗号/双引号)
static QStringList parse_csv_record(const QString& s) {
    QStringList cells;
    QString cur;
    bool in_q = false;
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s[i];
        if (in_q) {
            if (c == QLatin1Char('"')) {
                if (i + 1 < s.size() && s[i + 1] == QLatin1Char('"')) {
                    cur += c;
                    ++i;
                } else {
                    in_q = false;
                }
            } else {
                cur += c;
            }
        } else if (c == QLatin1Char('"') && cur.isEmpty()) {
            in_q = true;
        } else if (c == QLatin1Char(',')) {
            cells << cur;
            cur.clear();
        } else if (c == QLatin1Char('\n')) {
            break;
        } else {
            cur += c;
        }
    }
    cells << cur;
    return cells;
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QTemporaryDir tmp;
    if (!tmp.isValid()) return 2;
    const QString dir = tmp.path();

    // 1) ZIP 流式写读往返:3MB 伪随机+重复混合,分块推入
    QByteArray payload;
    quint32 seed = 12345;
    for (int i = 0; i < 3 * 1024 * 1024; ++i) {
        seed = seed * 1103515245 + 12345;
        payload.append(char((i % 4096 < 4000) ? (seed >> 16) & 0x3F : (seed >> 16)));
    }
    const QString zip_path = dir + QStringLiteral("/cap.bin.zip");
    {
        ZipEntryWriterDevice w(zip_path, QStringLiteral("cap.bin"));
        CHECK(w.open(QIODevice::WriteOnly), "zip writer open");
        bool ok = true;
        for (int off = 0; off < payload.size(); off += 65536)
            ok &= w.write(payload.mid(off, 65536)) == qMin(65536, int(payload.size()) - off);
        CHECK(ok, "zip writer streaming write");
        CHECK(w.finish(), "zip writer finish");
    }
    CHECK(zipstream::is_zip_file(zip_path), "is_zip_file");
    CHECK(zip_inner_entry_name(QStringLiteral("x.bin.zip"), QStringLiteral(".bin")) == QStringLiteral("x.bin"), "inner name no double bin");
    CHECK(zip_inner_entry_name(QStringLiteral("x.txt.zip"), QStringLiteral(".txt")) == QStringLiteral("x.txt"), "inner name no double txt");
    CHECK(zip_inner_entry_name(QStringLiteral("x.CSV.zip"), QStringLiteral(".csv")) == QStringLiteral("x.CSV"), "inner name no double csv case");
    CHECK(zip_inner_entry_name(QStringLiteral("x.zip"), QStringLiteral(".bin")) == QStringLiteral("x.bin"), "inner name appends bin");
    // 导出默认文件名前缀:协议注册 id → 大写去下划线(GW_2026 / gw_2026 → GW2026)
    CHECK(export_name_prefix(QStringLiteral("GW_2026")) == QStringLiteral("GW2026"), "prefix GW_2026");
    CHECK(export_name_prefix(QStringLiteral("gw_2026")) == QStringLiteral("GW2026"), "prefix gw_2026 (config default)");
    CHECK(export_name_prefix(QStringLiteral("GW_2022")) == QStringLiteral("GW2022"), "prefix GW_2022");
    CHECK(export_name_prefix(QStringLiteral("NW_2021")) == QStringLiteral("NW2021"), "prefix NW_2021");
    CHECK(export_name_prefix(QStringLiteral("nw_2026")) == QStringLiteral("NW2026"), "prefix nw_2026");
    CHECK(export_name_prefix(QString()) == QStringLiteral("BPLC"), "prefix empty -> BPLC");
    CHECK(export_name_prefix(QStringLiteral("__")) == QStringLiteral("BPLC"), "prefix punctuation only -> BPLC");
    // 默认名:年月日与时分秒之间双下划线,段内单下划线
    {
        const QDateTime t0(QDate(2026, 12, 23), QTime(15, 12, 23));
        CHECK(export_default_name(QStringLiteral("GW_2026"), t0) == QStringLiteral("GW2026__2026_12_23__15_12_23"),
              "default name GW2026__2026_12_23__15_12_23");
        CHECK(export_default_name(QStringLiteral("nw_2026"), t0) == QStringLiteral("NW2026__2026_12_23__15_12_23"),
              "default name NW2026 prefix");
        CHECK(export_default_name(QString(), t0) == QStringLiteral("BPLC__2026_12_23__15_12_23"),
              "default name BPLC fallback");
        CHECK(export_default_name(QStringLiteral("GW_2022"), t0).endsWith(QStringLiteral("_12_23__15_12_23")),
              "default name date/time separator");
    }
    // 导出期间 pending 封顶:未满放行,已满丢弃并计数,清空重置
    {
        PendingGate gate;
        CHECK(kMaxPendingEntries == 20000, "pending cap 20000");
        CHECK(gate.admit(0) && gate.admit(kMaxPendingEntries - 1) && gate.dropped == 0,
              "pending gate admits below cap");
        CHECK(!gate.admit(kMaxPendingEntries) && !gate.admit(kMaxPendingEntries + 5)
                  && gate.dropped == 2,
              "pending gate drops at cap and counts");
        gate.reset();
        CHECK(gate.dropped == 0 && gate.admit(0), "pending gate reset clears dropped");
    }
    // 状态栏选中摘要:2 行只给时间差;多于 2 行追加选中帧数(竖线分隔,不标 Σ)
    CHECK(format_span_us(999) == QStringLiteral("999 µs"), "span <1ms as us");
    CHECK(format_span_us(12345) == QStringLiteral("12.345 ms"), "span <1s as ms 3dp");
    CHECK(format_span_us(1234567) == QStringLiteral("1.234567 s"), "span >=1s as s 6dp");
    CHECK(format_span_us(-1500) == QStringLiteral("-1.500 ms"), "negative span sign");
    CHECK(selection_span_text(2, 12345, true) == QStringLiteral("ΔT: 12.345 ms (NTB)"),
          "two rows: delta only");
    CHECK(selection_span_text(2, 12345, false) == QStringLiteral("ΔT: 12.345 ms (本地时间)"),
          "two rows: local time source");
    CHECK(selection_span_text(5, 1234567, true) ==
              QStringLiteral("ΔT: 1.234567 s (NTB) | 帧数: 5"),
          "many rows: delta | frame count");
    CHECK(selection_span_text(3, 800000, false) ==
              QStringLiteral("ΔT: 800.000 ms (本地时间) | 帧数: 3"),
          "many rows: local time source");
    trl::set_enabled(true);
    CHECK(selection_span_text(4, 2000000, false) ==
              QStringLiteral("ΔT: 2.000000 s (Local time) | Frames: 4"),
          "many rows: english text");
    CHECK(selection_span_text(2, 2000, true) == QStringLiteral("ΔT: 2.000 ms (NTB)"),
          "two rows: english form");
    trl::set_enabled(false);
    // 选中区间汇总:行数按区间长度相加(不展开索引),首末行号取区间端点
    {
        QStandardItemModel m(20, 2);
        QItemSelection empty;
        SelectionSpan s0 = selection_span(empty);
        CHECK(s0.count == 0 && s0.first_row == -1 && s0.last_row == -1,
              "selection span: empty");
        QItemSelection contiguous;
        contiguous.select(m.index(3, 0), m.index(5, 1));
        SelectionSpan s1 = selection_span(contiguous);
        CHECK(s1.count == 3 && s1.first_row == 3 && s1.last_row == 5,
              "selection span: contiguous 3..5 -> count 3");
        QItemSelection sparse;
        sparse.select(m.index(1, 0), m.index(2, 1));
        sparse.select(m.index(7, 0), m.index(9, 1));
        SelectionSpan s2 = selection_span(sparse);
        CHECK(s2.count == 5 && s2.first_row == 1 && s2.last_row == 9,
              "selection span: sparse 1..2 + 7..9 -> count 5, span 1..9");
        QItemSelection reversed;
        reversed.select(m.index(15, 0), m.index(16, 1));
        reversed.select(m.index(4, 0), m.index(4, 1));
        SelectionSpan s3 = selection_span(reversed);
        CHECK(s3.count == 3 && s3.first_row == 4 && s3.last_row == 16,
              "selection span: ranges out of order -> min/max endpoints");
        QItemSelection single;
        single.select(m.index(12, 0), m.index(12, 1));
        CHECK(selection_span(single).count == 1, "selection span: single row -> count 1");
    }
    CHECK(zipstream::first_supported_entry_name(zip_path) == QStringLiteral("cap.bin"),
          "entry name sniff");
    {
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(zip_path, 64 * 1024 * 1024, &err);
        CHECK(dev != nullptr, "open_maybe_zip zip");
        QByteArray back;
        while (dev) {
            const QByteArray chunk = dev->read(100000);
            if (chunk.isEmpty()) break;
            back += chunk;
        }
        CHECK(back == payload, "zip round-trip bytes identical");
        auto* zr = qobject_cast<ZipEntryReaderDevice*>(dev);
        CHECK(zr && zr->stream_ok(), "zip stream ok (CRC)");
        delete dev;
    }
    // 非 zip 文件直通
    {
        const QString plain = dir + QStringLiteral("/plain.bin");
        QFile f(plain);
        CHECK(f.open(QIODevice::WriteOnly), "plain write open");
        f.write(payload.left(1000));
        f.close();
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(plain, 1024, &err);
        CHECK(dev && dev->readAll() == payload.left(1000), "plain file passthrough");
        delete dev;
    }
    // 2) 解压量上限
    {
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(zip_path, 1024 * 1024, &err);
        CHECK(dev == nullptr && !err.isEmpty(), "uncompressed cap rejects");
        delete dev;
    }
    // 3) zip-slip 条目拒绝(miniz 直写穿越名条目)
    {
        const QString evil = dir + QStringLiteral("/evil.zip");
        mz_zip_archive zip;
        std::memset(&zip, 0, sizeof(zip));
        const QByteArray name = "../evil.bin";
        const QByteArray body = "x";
        bool ok = mz_zip_writer_init_file(&zip, evil.toUtf8().constData(), 0) != 0;
        ok &= mz_zip_writer_add_mem(&zip, name.constData(), body.constData(),
                                    size_t(body.size()), MZ_DEFAULT_COMPRESSION) != 0;
        ok &= mz_zip_writer_finalize_archive(&zip) != 0;
        mz_zip_writer_end(&zip);
        CHECK(ok, "craft slip zip");
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(evil, 1024 * 1024, &err);
        CHECK(dev == nullptr && err.contains(QStringLiteral("unsafe")),
              "zip-slip entry rejected");
        delete dev;
    }
    // 4) ReaderWorker 经工厂透明导入 .zip 回放(两帧 0x3C 封装)
    {
        QByteArray bin;
        for (int k = 0; k < 2; ++k) {
            QByteArray data;
            data.append(char(20)).append(char(0));          // dlen
            data.append(4, char(0));                        // ts
            data.append(4, char(0));                        // phr/option/ch/isRF
            data.append(16, char(0x11 + k));                // MPDU 占位
            bin.append(char(0x3C)).append(data).append(char(0x3E));
        }
        const QString rp = dir + QStringLiteral("/replay.zip");
        ZipEntryWriterDevice w(rp, QStringLiteral("replay.bin"));
        w.open(QIODevice::WriteOnly);
        w.write(bin);
        CHECK(w.finish(), "replay zip write");
        ReaderWorker reader;
        reader.set_file_device_factory(
            [](const QString& path, QString* err) {
                return zipstream::open_maybe_zip(path, 64 * 1024 * 1024, err);
            });
        int frames = 0;
        QObject::connect(&reader, &ReaderWorker::frame_ready, &reader,
                         [&frames](BplcFrame, quint64) { ++frames; });
        ReaderConfig cfg;
        cfg.mode = ReaderMode::FilePlayback;
        cfg.file_path = rp;
        reader.start_reading(cfg);
        CHECK(frames == 2, "zip replay frames via factory");
    }
    // 5) CSV 字段树列:转义往返 + 树文本含帧头节点
    {
        PacketEntry e;
        e.accepted = false;
        e.reason = QStringLiteral("bad, \"quoted\"\nreason");
        e.raw_bytes = QByteArray(32, char(0xAB));
        const QString tree = field_tree_text(e);
        CHECK(tree.contains(QStringLiteral("Dropped Frame")), "tree text root");
        CHECK(tree.contains(QStringLiteral("Frame (raw) [32B]")), "tree text raw node");
        const QString row = QStringLiteral("1,") + csv_escape_cell(tree)
                          + QStringLiteral(",end\n");
        const QStringList cells = parse_csv_record(row);
        CHECK(cells.size() == 3 && cells[1] == tree && cells[2] == QStringLiteral("end"),
              "csv tree cell parse-back identical");
    }

    // 6) CRC 篡改:局部头偏移14 / 中央目录偏移16 分别改坏,读端必须报错
    for (int which = 0; which < 2; ++which) {
        QFile src(zip_path);
        src.open(QIODevice::ReadOnly);
        QByteArray bytes = src.readAll();
        src.close();
        int at = -1;
        if (which == 0) {
            at = 14;  // 本地文件头 CRC32
        } else {
            const int cd = bytes.indexOf(QByteArray("PK\x01\x02", 4));
            at = cd >= 0 ? cd + 16 : -1;  // 中央目录 CRC32
        }
        CHECK(at >= 0 && at < bytes.size(), "locate crc field");
        bytes[at] = char(bytes[at] ^ 0xFF);
        const QString bad = dir + QStringLiteral("/badcrc%1.zip").arg(which);
        QFile bf(bad);
        bf.open(QIODevice::WriteOnly);
        bf.write(bytes);
        bf.close();
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(bad, 64 * 1024 * 1024, &err);
        // 本地头 CRC 篡改在 open 即拒;中央目录篡改读到 EOF 才发现
        if (!dev) {
            CHECK(err.contains(QStringLiteral("CRC")),
                  which == 0 ? "local crc tamper detected" : "central crc tamper detected");
            continue;
        }
        QByteArray back;
        while (dev) {
            const QByteArray chunk = dev->read(100000);
            if (chunk.isEmpty()) break;
            back += chunk;
        }
        auto* zr = qobject_cast<ZipEntryReaderDevice*>(dev);
        CHECK(zr && !zr->stream_ok() && zr->stream_error().contains(QStringLiteral("CRC")),
              which == 0 ? "local crc tamper detected" : "central crc tamper detected");
        delete dev;
    }
    // 7) 条目选择:csv 在前 bin 在后选 bin;只有 csv 时拒绝
    {
        const QString mixed = dir + QStringLiteral("/mixed.zip");
        mz_zip_archive zip;
        std::memset(&zip, 0, sizeof(zip));
        bool ok = mz_zip_writer_init_file(&zip, mixed.toUtf8().constData(), 0) != 0;
        ok &= mz_zip_writer_add_mem(&zip, "a.csv", "x,y", 3, MZ_DEFAULT_COMPRESSION) != 0;
        ok &= mz_zip_writer_add_mem(&zip, "b.bin", "zz", 2, MZ_DEFAULT_COMPRESSION) != 0;
        ok &= mz_zip_writer_finalize_archive(&zip) != 0;
        mz_zip_writer_end(&zip);
        CHECK(ok, "craft mixed zip");
        CHECK(zipstream::first_supported_entry_name(mixed) == QStringLiteral("b.bin"),
              "entry selection skips csv");
        const QString csvonly = dir + QStringLiteral("/csvonly.zip");
        std::memset(&zip, 0, sizeof(zip));
        ok = mz_zip_writer_init_file(&zip, csvonly.toUtf8().constData(), 0) != 0;
        ok &= mz_zip_writer_add_mem(&zip, "a.csv", "x,y", 3, MZ_DEFAULT_COMPRESSION) != 0;
        ok &= mz_zip_writer_finalize_archive(&zip) != 0;
        mz_zip_writer_end(&zip);
        QString err;
        QIODevice* dev = zipstream::open_maybe_zip(csvonly, 1024 * 1024, &err);
        CHECK(dev == nullptr && err.contains(QStringLiteral("no supported entry")),
              "csv-only zip rejected");
        delete dev;
    }
    // 8) 导出 zip 不带空 zip64 extra(本地头 extra 段无 0x0001)
    {
        QFile f(zip_path);
        f.open(QIODevice::ReadOnly);
        const QByteArray head = f.read(4096);
        const int name_len = quint8(head[26]) | (quint8(head[27]) << 8);
        const int extra_len = quint8(head[28]) | (quint8(head[29]) << 8);
        bool has_zip64 = false;
        for (int off = 30 + name_len; off + 4 <= 30 + name_len + extra_len;) {
            const int id = quint8(head[off]) | (quint8(head[off + 1]) << 8);
            const int len = quint8(head[off + 2]) | (quint8(head[off + 3]) << 8);
            if (id == 0x0001) has_zip64 = true;
            off += 4 + len;
        }
        CHECK(!has_zip64, "no empty zip64 extra");
    }
    // 9) CSV 公式注入转义
    CHECK(csv_escape_cell(QStringLiteral("=1+1")) == QStringLiteral("'=1+1"),
          "csv formula equals escaped");
    CHECK(csv_escape_cell(QStringLiteral(" @SUM(A1)")) == QStringLiteral("' @SUM(A1)"),
          "csv formula at escaped");
    CHECK(csv_escape_cell(QStringLiteral("-abc")) == QStringLiteral("'-abc"),
          "csv formula minus escaped");
    CHECK(csv_escape_cell(QStringLiteral("STA-1")) == QStringLiteral("STA-1"),
          "csv normal cell untouched");
    // 单独的 - 与纯数字不加前缀(拒收帧帧型列、负数)
    CHECK(csv_escape_cell(QStringLiteral("-")) == QStringLiteral("-"),
          "csv lone minus untouched");
    CHECK(csv_escape_cell(QStringLiteral("-5")) == QStringLiteral("-5"),
          "csv negative int untouched");
    CHECK(csv_escape_cell(QStringLiteral("+3.14")) == QStringLiteral("+3.14"),
          "csv signed decimal untouched");
    CHECK(csv_escape_cell(QStringLiteral("-1.5e3")) == QStringLiteral("-1.5e3"),
          "csv signed exponent untouched");
    CHECK(csv_escape_cell(QStringLiteral("-1+1")) == QStringLiteral("'-1+1"),
          "csv minus expression still escaped");
    // 10) 可选基准:ZIP_PROBE_BENCH=1 时 100k 帧字段树文本渲染耗时
    if (qEnvironmentVariableIsSet("ZIP_PROBE_BENCH")) {
        PacketEntry e;
        e.accepted = false;
        e.reason = QStringLiteral("bench");
        e.raw_bytes = QByteArray(64, char(0x5A));
        QElapsedTimer t;
        t.start();
        qint64 chars = 0;
        for (int i = 0; i < 100000; ++i) chars += field_tree_text(e).size();
        qInfo("bench field_tree_text 100k dropped frames: %lld ms, %lld chars",
              qint64(t.elapsed()), chars);
        PacketEntry a;
        a.accepted = true;
        a.raw_bytes = QByteArray(64, char(0x5A));
        t.restart();
        chars = 0;
        for (int i = 0; i < 100000; ++i) chars += field_tree_text(a).size();
        qInfo("bench field_tree_text 100k accepted frames: %lld ms, %lld chars",
              qint64(t.elapsed()), chars);
    }
    qInfo("zip-stream-probe: %d pass, %d fail", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
