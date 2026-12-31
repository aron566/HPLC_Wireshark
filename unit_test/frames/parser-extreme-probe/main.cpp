// 极值报文崩溃探针:CRC 正确、逐字段上下极限/非法值的报文喂四内置解析器。
//
// 口径:种子帧(入库构造帧/实抓帧)逐字节、逐 16 位字段设极值
// (00/FF/7F/80、0000/FFFF/7FFF/8000),另加截断、扩展、全零/全 FF 体与
// 确定性伪随机多字段极值;每例变异后重算 FCH CRC24,并按解析出的 PB
// 几何重算逐块 PB CRC24、按块体映射重算 MSDU 尾 CRC32(映射校验不过
// 则跳过该层),保证深路径拿到的是 CRC 正确的非法字段帧,而不是在
// CRC 门口被拒的帧。断言:不崩溃、不死循环、字段树深度/节点数有界,
// 且确有相当比例帧被接受并通过 FCH CRC(证明真进了深路径)。
// 确定性:固定种子 LCG,例数恒定,CI 时长秒级。
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <cstdio>
#include <memory>
#include <vector>
#include "bplcframe.h"
#include "crc.h"
#include "gw_2022_parser.h"
#include "gw_2026_parser.h"
#include "nw_2021_parser.h"
#include "nw_2026_parser.h"

namespace {

long g_cases = 0;
long g_accepted = 0;
long g_fch_ok = 0;
long g_pb_ok = 0;
long g_msdu = 0;
int g_fail = 0;

void put24(QByteArray& d, int at, quint32 v) {
    d[at] = char(v & 0xFF);
    d[at + 1] = char((v >> 8) & 0xFF);
    d[at + 2] = char((v >> 16) & 0xFF);
}
void put32(QByteArray& d, int at, quint32 v) {
    for (int i = 0; i < 4; ++i) d[at + i] = char((v >> (8 * i)) & 0xFF);
}

// FCH CRC24 恒在 MPDU 字节 13..15(覆盖前 13B)
void repair_fch(QByteArray& mpdu) {
    if (mpdu.size() < 16) return;
    const quint32 c = crc24_lsb(reinterpret_cast<const quint8*>(mpdu.constData()), 16);
    put24(mpdu, 13, c);
}

struct ParserSet {
    std::unique_ptr<IProtocolParser> p[4];
    const char* name[4] = {"gw2022", "gw2026", "nw2021", "nw2026"};
    bool is_gw[4] = {true, true, false, false};
    ParserSet() {
        p[0] = std::make_unique<GW_2022_Parser>();
        p[1] = std::make_unique<GW_2026_Parser>();
        p[2] = std::make_unique<NW_2021_Parser>();
        p[3] = std::make_unique<NW_2026_Parser>();
    }
};

ParseResult parse_raw(IProtocolParser* parser, const QByteArray& mpdu, bool is_rf) {
    BplcFrame in;
    in.data = QByteArray(1, char(is_rf ? 1 : 0)) + mpdu;
    in.meta.from_raw = true;
    in.meta.has_time_tag = false;
    in.meta.frame_time = QDateTime::fromMSecsSinceEpoch(0);
    MsduState st;
    ParseFilter f;
    return parser->parse(in, st, f);
}

// 按解析出的 PB 几何重算逐块 CRC24;几何不合理则不动
void repair_pb(QByteArray& mpdu, const ParseResult& r) {
    const int pb_size = r.mpdu.pb_size;
    const int pb_num = r.mpdu.pb_num;
    if (pb_size < 16 || pb_size > 600 || pb_num <= 0 || pb_num > 64) return;
    for (int base : {16, 32}) {
        if (base + pb_num * pb_size > mpdu.size()) continue;
        for (int i = 0; i < pb_num; ++i) {
            const int at = base + i * pb_size;
            const quint32 c = crc24_lsb(
                reinterpret_cast<const quint8*>(mpdu.constData()) + at, pb_size);
            put24(mpdu, at + pb_size - 3, c);
        }
        return;
    }
}

// 按块体映射把 MSDU 尾 CRC32 写回帧内:先逐字节核映射与 msdu_body 一致,
// 一致才写(聚合/多站/重排帧映射对不上,跳过该层,不臆测)
void repair_msdu_crc32(QByteArray& mpdu, const ParseResult& r, bool is_gw) {
    const QByteArray& body = r.msdu_body;
    if (body.size() < 8) return;
    const int pb_size = r.mpdu.pb_size;
    const int head = is_gw ? 1 : 4;
    const int tail_rsv = is_gw ? 0 : 1;
    if (pb_size < 16 || pb_size > 600) return;
    const int body_len = pb_size - head - tail_rsv - 3;
    if (body_len <= 0) return;
    for (int base : {16, 32}) {
        auto raw_at = [&](int k) {
            return base + (k / body_len) * pb_size + head + (k % body_len);
        };
        if (raw_at(body.size() - 1) >= mpdu.size()) continue;
        bool match = true;
        for (int k = 0; k < body.size(); ++k) {
            if (mpdu[raw_at(k)] != body[k]) { match = false; break; }
        }
        if (!match) continue;
        QByteArray fixed = body;
        const quint32 c = crc32_le(
            reinterpret_cast<const quint8*>(fixed.constData()), fixed.size());
        put32(fixed, fixed.size() - 4, c);
        for (int k = int(body.size()) - 4; k < body.size(); ++k)
            mpdu[raw_at(k)] = fixed[k];
        return;
    }
}

bool tree_bounded(const QVector<MsduFieldNode>& nodes, int depth, long& count) {
    if (depth > 200) return false;
    for (const auto& n : nodes) {
        if (++count > 200000) return false;
        if (!tree_bounded(n.children, depth + 1, count)) return false;
    }
    return true;
}

// 一例:变异帧 -> 修 CRC(FCH -> PB -> MSDU CRC32 -> PB 再修) -> 终解析断言
void run_case(ParserSet& ps, int pi, QByteArray mpdu, bool is_rf) {
    repair_fch(mpdu);
    ParseResult r1 = parse_raw(ps.p[pi].get(), mpdu, is_rf);
    repair_pb(mpdu, r1);
    ParseResult r2 = parse_raw(ps.p[pi].get(), mpdu, is_rf);
    repair_msdu_crc32(mpdu, r2, ps.is_gw[pi]);
    repair_pb(mpdu, r2);
    repair_fch(mpdu);
    ParseResult r = parse_raw(ps.p[pi].get(), mpdu, is_rf);
    ++g_cases;
    if (r.accept) ++g_accepted;
    if (r.mpdu.fch_crc_ok) ++g_fch_ok;
    if (r.mpdu.pb_crc_ok) ++g_pb_ok;
    if (r.msdu.present) ++g_msdu;
    long nodes = 0;
    if (!tree_bounded(r.msdu.tree, 0, nodes)) {
        std::printf("FAIL: %s 字段树深度/节点数越界\n", ps.name[pi]);
        ++g_fail;
    }
}

QByteArray read_file(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

// 3C/3E+3D 容器 -> 裸 MPDU(剥 10B 物理头 dlen2+ts4+phr/option/channel/isRF)
QByteArray container_to_mpdu(const QByteArray& buf) {
    const int i = buf.indexOf(char(0x3C));
    const int j = i < 0 ? -1 : buf.indexOf(char(0x3E), i);
    if (i < 0 || j < 0) return {};
    QByteArray esc = buf.mid(i + 1, j - i - 1);
    QByteArray out;
    for (int k = 0; k < esc.size(); ++k) {
        quint8 b = quint8(esc[k]);
        if (b == 0x3D && k + 1 < esc.size()) out.append(char(0xFF - quint8(esc[++k])));
        else out.append(char(b));
    }
    return out.size() > 10 ? out.mid(10) : QByteArray();
}

struct Seed {
    QByteArray mpdu;
    int parser;  // 本家解析器下标
};

quint32 g_lcg = 0x2545F491u;
quint32 rnd() {  // 确定性 LCG,固定种子
    g_lcg = g_lcg * 1664525u + 1013904223u;
    return g_lcg >> 8;
}

}  // namespace

int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    // 种子目录:argv[1] 优先,否则相对本探针的 frame-probe 目录
    QString dir = argc > 1 ? QString::fromLocal8Bit(argv[1])
                           : QStringLiteral("../../frames/frame-probe");
    if (!QDir(dir).exists()) {
        std::printf("FAIL: 种子目录不存在: %s\n", qPrintable(dir));
        return 1;
    }
    std::vector<Seed> seeds;
    auto add_raw = [&](const char* file, int parser) {
        QByteArray d = read_file(dir + QLatin1Char('/') + QLatin1String(file));
        if (!d.isEmpty()) seeds.push_back({d, parser});
    };
    auto add_container = [&](const char* file, int parser) {
        QByteArray d = container_to_mpdu(
            read_file(dir + QLatin1Char('/') + QLatin1String(file)));
        if (!d.isEmpty()) seeds.push_back({d, parser});
    };
    add_raw("gw2026_ofdma_sim.bin", 1);
    add_raw("gw2026_tda_sim.bin", 1);
    add_raw("nw2026_ul_ofdma_data.bin", 3);
    add_raw("nw2026_trigger.bin", 3);
    add_raw("nw2026_dl_sack.bin", 3);
    add_container("nw_frame_20261021.bin", 2);
    add_container("nw_frame_20261022c.bin", 2);
    if (seeds.size() != 7) {
        std::printf("FAIL: 种子帧不齐 (%d/7)\n", int(seeds.size()));
        return 1;
    }

    ParserSet ps;
    const quint8 byte_vals[] = {0x00, 0xFF, 0x7F, 0x80};
    const quint16 word_vals[] = {0x0000, 0xFFFF, 0x7FFF, 0x8000};

    for (const Seed& s : seeds) {
        // 种子本身先过一遍(载波 + 无线)
        run_case(ps, s.parser, s.mpdu, false);
        run_case(ps, s.parser, s.mpdu, true);
        // 逐字节极值:前 64B 逐个,其后步长 4
        for (int i = 0; i < s.mpdu.size(); i += (i < 64 ? 1 : 4)) {
            for (quint8 v : byte_vals) {
                QByteArray m = s.mpdu;
                m[i] = char(v);
                run_case(ps, s.parser, m, false);
            }
        }
        // 逐 16 位字段极值(步长 4B,小端)
        for (int i = 0; i + 1 < s.mpdu.size(); i += 4) {
            for (quint16 v : word_vals) {
                QByteArray m = s.mpdu;
                m[i] = char(v & 0xFF);
                m[i + 1] = char(v >> 8);
                run_case(ps, s.parser, m, false);
            }
        }
        // 截断与扩展
        for (int len : {0, 1, 4, 15, 16, 17, 31, 32, 64}) {
            if (len < s.mpdu.size()) run_case(ps, s.parser, s.mpdu.left(len), false);
        }
        run_case(ps, s.parser, s.mpdu.left(s.mpdu.size() / 2), false);
        run_case(ps, s.parser, s.mpdu.left(s.mpdu.size() - 1), false);
        for (int ext : {1, 64, 512}) {
            run_case(ps, s.parser, s.mpdu + QByteArray(ext, char(0xFF)), false);
            QByteArray pat = s.mpdu;
            for (int i = 0; i < ext; ++i) pat.append(char(i & 0xFF));
            run_case(ps, s.parser, pat, false);
        }
        // 确定性伪随机多字段极值
        for (int n = 0; n < 600; ++n) {
            QByteArray m = s.mpdu;
            const int hits = 1 + int(rnd() % 8);
            for (int h = 0; h < hits; ++h) {
                const int at = int(rnd() % quint32(m.size()));
                m[at] = char(byte_vals[rnd() % 4]);
            }
            run_case(ps, s.parser, m, (n & 7) == 0);
        }
    }

    // 合成极值体喂全部四解析器(帧型/版本域逐值 + 全零/全 FF/图案体)
    for (int pi = 0; pi < 4; ++pi) {
        for (int size : {16, 32, 64, 256, 1040}) {
            run_case(ps, pi, QByteArray(size, char(0x00)), false);
            run_case(ps, pi, QByteArray(size, char(0xFF)), false);
            QByteArray pat;
            for (int i = 0; i < size; ++i) pat.append(char((i * 37) & 0xFF));
            run_case(ps, pi, pat, true);
        }
        for (int ft = 0; ft < 8; ++ft) {
            for (int ver = 0; ver < 4; ++ver) {
                QByteArray m(64, char(0x00));
                m[0] = char(ft | (ver << 4));
                m[12] = char(ver << 4);
                run_case(ps, pi, m, false);
            }
        }
        for (int n = 0; n < 400; ++n) {
            const int size = 16 + int(rnd() % 512);
            QByteArray m(size, char(0));
            for (int i = 0; i < size; ++i) m[i] = char(rnd() & 0xFF);
            run_case(ps, pi, m, (n & 3) == 0);
        }
    }

    std::printf("cases=%ld accepted=%ld fch_crc_ok=%ld pb_crc_ok=%ld msdu_present=%ld\n",
                g_cases, g_accepted, g_fch_ok, g_pb_ok, g_msdu);
    // 深路径证据:FCH CRC 修后绝大多数应通过且有帧被接受,否则探针没测到东西
    if (g_fch_ok < g_cases / 2) {
        std::printf("FAIL: fch_crc_ok 占比过低,CRC 修复未生效\n");
        ++g_fail;
    }
    if (g_accepted == 0 || g_msdu == 0) {
        std::printf("FAIL: 无接受帧/MSDU,深路径未覆盖\n");
        ++g_fail;
    }
    if (g_fail == 0)
        std::printf("RESULT: ALL PASS (%ld checks)\n", g_cases);
    else
        std::printf("RESULT: %d failures\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
