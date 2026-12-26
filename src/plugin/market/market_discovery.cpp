/// @file market_discovery.cpp
/// @brief 插件市场数据源实现:官方 feed + 社区插件(聚合目录 → 实时 topic 搜索 → 缓存),见 market_discovery.h
#include "market_discovery.h"

#include <algorithm>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QUrl>
#include <QVector>

#include "appconfig.h"
#include "i18n.h"
#include "net_size_cap.h"
#include "updatemirror.h"

namespace {
// 中→英注册(文件级)
struct I18nRegMarketDiscovery {
    I18nRegMarketDiscovery() {
        trl::register_en("不支持的链接类型", "Unsupported Link Type");
        trl::register_en("文本超出大小上限", "Text Exceeds the Size Limit");
        trl::register_en("插件列表格式无效", "Invalid Plugin Feed Format");
        trl::register_en("GitHub 搜索结果解析错误：%1", "GitHub Search Result Parse Error: %1");
        trl::register_en("GitHub 接口限流", "GitHub API Rate Limited");
        trl::register_en("无效的 topic：%1", "Invalid Topic: %1");
        trl::register_en("聚合目录无效：%1", "Invalid Community Catalog: %1");
        trl::register_en("官方列表校验已锚定", "Official List Verified (Anchored)");
        trl::register_en("官方列表校验已锚定（缓存复核）",
                         "Official List Verified (Anchored, Cache Rechecked)");
        trl::register_en("官方列表未锚定校验", "Official List Not Anchored");
        trl::register_en("官方列表校验不一致，已拒绝该文件",
                         "Official List Verification Mismatch, File Rejected");
        trl::register_en("社区聚合目录校验已锚定",
                         "Community Catalog Verified (Anchored)");
        trl::register_en("社区插件缓存校验已锚定（缓存复核）",
                         "Community Plugins Verified (Anchored, Cache Rechecked)");
        trl::register_en("社区聚合目录校验不一致，已拒绝该文件",
                         "Community Catalog Verification Mismatch, File Rejected");
        trl::register_en("社区插件来自自定义聚合目录，未经官方校验锚定",
                         "Community Plugins from a Custom Catalog, Not Anchored");
        trl::register_en("社区插件来自实时搜索，未经官方校验锚定",
                         "Community Plugins from Live Search, Not Anchored");
        trl::register_en("社区插件来自缓存，未锚定校验",
                         "Community Plugins from Cache, Not Anchored");
        trl::register_en("社区插件为本会话上次结果，未在本轮锚定校验",
                         "Community Plugins from This Session, Not Anchored This Load");
        trl::register_en("社区聚合目录未锚定校验", "Community Catalog Not Anchored");
        trl::register_en("官方校验服务不可达，官方列表未锚定校验",
                         "Official Verification Service Unreachable, Official List Not Anchored");
        trl::register_en("官方校验服务不可达，社区插件未锚定校验",
                         "Official Verification Service Unreachable, Community Plugins Not Anchored");
        trl::register_en("官方校验清单未发布，官方列表未锚定校验",
                         "Official Verification Manifest Not Published, Official List Not Anchored");
        trl::register_en("官方校验清单未发布社区目录校验，社区插件未锚定校验",
                         "Community Catalog Check Not Published, Community Plugins Not Anchored");
        trl::register_en("官方校验清单与官方列表地址不一致，未锚定校验",
                         "Official Verification Manifest URL Mismatch for the Official List, Not Anchored");
        trl::register_en("官方校验清单与社区目录地址不一致，未锚定校验",
                         "Official Verification Manifest URL Mismatch for the Community Catalog, Not Anchored");
        trl::register_en("官方校验已关闭，官方列表未锚定校验",
                         "Official Verification Disabled, Official List Not Anchored");
        trl::register_en("官方校验已关闭，社区插件未锚定校验",
                         "Official Verification Disabled, Community Plugins Not Anchored");
        trl::register_en("官方校验未启用，社区插件未锚定校验",
                         "Official Verification Not Enabled, Community Plugins Not Anchored");
        trl::register_en("官方列表来自旧缓存（无校验标记），未锚定校验",
                         "Official List from an Old Cache Without an Anchor Mark, Not Anchored");
        trl::register_en("官方列表来自缓存，未锚定校验",
                         "Official List from Cache, Not Anchored");
        trl::register_en("官方列表缓存与当前官方校验清单不一致，未锚定校验",
                         "Official List Cache Differs from the Current Manifest, Not Anchored");
        trl::register_en("官方列表缓存校验标记不一致，已拒绝该缓存，未锚定校验",
                         "Official List Cache Anchor Mark Mismatch, Cache Rejected, Not Anchored");
        trl::register_en("官方列表为内置副本，未锚定校验",
                         "Official List Is the Built-In Copy, Not Anchored");
        trl::register_en("社区插件来自旧缓存（无校验标记），未锚定校验",
                         "Community Plugins from an Old Cache Without an Anchor Mark, Not Anchored");
        trl::register_en("社区插件来自自定义聚合目录缓存，未经官方校验锚定",
                         "Community Plugins from a Custom Catalog Cache, Not Anchored");
        trl::register_en("社区插件缓存与当前官方校验清单不一致，未锚定校验",
                         "Community Plugin Cache Differs from the Current Manifest, Not Anchored");
        trl::register_en("社区插件缓存校验标记不一致，已拒绝该缓存，未锚定校验",
                         "Community Plugin Cache Anchor Mark Mismatch, Cache Rejected, Not Anchored");
        trl::register_en("官方校验不一致：期望 %1，实际 %2，来源 %3",
                         "Official Verification Mismatch: Expected %1, Got %2, Source %3");
        trl::register_en("官方校验清单无效：%1", "Invalid Official Verification Manifest: %1");
        trl::register_en("官方列表未远端下载，未锚定校验",
                         "Official List Not Downloaded, Not Anchored");
        trl::register_en("官方校验地址被拒绝（只允许 https）：%1，未锚定校验",
                         "Official Verification URL Rejected (https Only): %1, Not Anchored");
    }
};
const I18nRegMarketDiscovery g_i18n_reg_market_discovery;

constexpr int kCacheFormat = 1;
const char kOfficialCacheFile[] = "official.json";
const char kTopicCacheFile[] = "topic.json";
const char kEmbeddedFeed[] = ":/market/market.json";
const char kOfficialCatalog[] =
    "https://raw.githubusercontent.com/aron566/BPLC_Plugin_Market/dist/community.json";
const char kAnchorManifest[] = "https://market.aron566.dpdns.org/api/manifest";

/// GitHub 登录名:字母数字与连字符,≤ 39
bool valid_owner(const QString& s) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9](?:[A-Za-z0-9-]{0,38})$"));
    return re.match(s).hasMatch();
}
/// 仓库名:字母数字 . _ -,不得为 . / ..
bool valid_repo_name(const QString& s) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9._-]{1,100}$"));
    return re.match(s).hasMatch() && s != QStringLiteral(".") &&
           s != QStringLiteral("..");
}
/// 分支名:字母数字 . _ - /,不含 ..、不以 / 开头或结尾
bool valid_branch(const QString& s) {
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9._/-]{1,255}$"));
    return re.match(s).hasMatch() && !s.contains(QStringLiteral("..")) &&
           !s.startsWith(QLatin1Char('/')) && !s.endsWith(QLatin1Char('/')) &&
           !s.contains(QStringLiteral("//"));
}

/// 社区条目只认 https(官方 feed 不受此限)
bool is_https_url(const QString& url) {
    const QUrl u(url);
    return u.scheme().toLower() == QStringLiteral("https") && !u.host().isEmpty();
}

/// 官方仓库:不进 topic 社区列表(官方条目只从官方 feed 陈列,不重复)
bool is_official_repo(const QString& full_name) {
    static const char* const kOfficial[] = {"aron566/BPLC_Plugin_Market",
                                            "aron566/HPLC_Wireshark"};
    for (const char* o : kOfficial)
        if (full_name.compare(QLatin1String(o), Qt::CaseInsensitive) == 0) return true;
    return false;
}

/// feed 至少是含 plugins 数组的对象(与镜像探活 looks_like_manifest 一致)
bool looks_like_feed(const QByteArray& body) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    return doc.isObject() && doc.object().value(QStringLiteral("plugins")).isArray();
}

QJsonObject read_cache_object(const QString& dir, const char* name) {
    const QByteArray raw = market_discovery::read_cache(dir, QString::fromLatin1(name));
    if (raw.isEmpty()) return {};
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject()) return {};
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("format")).toInt() != kCacheFormat) return {};
    return o;
}
}  // namespace

// ============================== 静态工具 ==============================

QString market_discovery::default_topic() {
    // 环境变量只要设置了就生效(空串=关闭),便于离线站点/测试一键关掉
    if (qEnvironmentVariableIsSet("BPLC_MARKET_TOPIC"))
        return qEnvironmentVariable("BPLC_MARKET_TOPIC").trimmed();
    return appcfg::plugin_market_topic();
}

bool market_discovery::is_valid_topic(const QString& topic) {
    static const QRegularExpression re(QStringLiteral("^[a-z0-9][a-z0-9-]{0,49}$"));
    return re.match(topic).hasMatch();
}

QString market_discovery::search_url(const QString& topic) {
    return QStringLiteral("https://api.github.com/search/repositories?q=topic:%1"
                          "&sort=stars&order=desc&per_page=%2")
        .arg(topic)
        .arg(kTopicPerPage);
}

QList<MarketTopicRepo> market_discovery::parse_search(const QByteArray& json,
                                                      QString* err, int cap) {
    QList<MarketTopicRepo> out;
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (err) *err = trl::L("GitHub 搜索结果解析错误：%1").arg(pe.errorString());
        return out;
    }
    const QJsonObject root = doc.object();
    if (!root.value(QStringLiteral("items")).isArray()) {
        // 错误响应形如 {"message": "...", "documentation_url": ...}
        if (err)
            *err = trl::L("GitHub 搜索结果解析错误：%1")
                       .arg(root.value(QStringLiteral("message")).toString(
                           QStringLiteral("no items")));
        return out;
    }
    QSet<QString> seen;
    for (const QJsonValue& iv : root.value(QStringLiteral("items")).toArray()) {
        const QJsonObject o = iv.toObject();
        // fork / 归档 / 禁用仓库不陈列(fork 多为原仓的复制,易被用来抢注同名)
        if (o.value(QStringLiteral("archived")).toBool() ||
            o.value(QStringLiteral("disabled")).toBool() ||
            o.value(QStringLiteral("fork")).toBool())
            continue;
        MarketTopicRepo r;
        r.owner = o.value(QStringLiteral("owner")).toObject()
                      .value(QStringLiteral("login")).toString();
        r.name = o.value(QStringLiteral("name")).toString();
        r.default_branch = o.value(QStringLiteral("default_branch")).toString();
        if (!valid_owner(r.owner) || !valid_repo_name(r.name) ||
            !valid_branch(r.default_branch)) {
            qWarning("[market] topic: skip repo with unsafe owner/name/branch");
            continue;
        }
        r.full_name = r.owner + QLatin1Char('/') + r.name;
        if (is_official_repo(r.full_name)) continue;
        if (seen.contains(r.full_name.toLower())) continue;
        seen.insert(r.full_name.toLower());
        // 主页地址自行拼接(不信任响应里的 html_url)
        r.html_url = QStringLiteral("https://github.com/") + r.full_name;
        r.stars = qMax(0, o.value(QStringLiteral("stargazers_count")).toInt());
        out.append(r);
    }
    // stars 多者在前(同名社区条目按此顺序取舍);同星数保持响应顺序
    std::stable_sort(out.begin(), out.end(),
                     [](const MarketTopicRepo& a, const MarketTopicRepo& b) {
                         return a.stars > b.stars;
                     });
    if (out.size() > cap) out = out.mid(0, cap);
    return out;
}

QString market_discovery::raw_market_url(const MarketTopicRepo& repo) {
    return QStringLiteral("https://raw.githubusercontent.com/%1/%2/%3/market.json")
        .arg(repo.owner, repo.name, repo.default_branch);
}

bool market_discovery::is_rate_limited(int http_status,
                                       const QByteArray& remaining_header,
                                       const QByteArray& body) {
    if (http_status == 429) return true;
    if (http_status != 403) return false;
    if (remaining_header.trimmed() == "0") return true;
    return body.toLower().contains("rate limit");
}

QList<MarketPlugin> market_discovery::parse_unofficial(const QByteArray& json,
                                                       const MarketTopicRepo& repo,
                                                       const QString& raw_url,
                                                       QStringList* dropped) {
    QList<MarketPlugin> out;
    if (!looks_like_feed(json)) {
        if (dropped) *dropped << QStringLiteral("*@%1: invalid market.json").arg(repo.full_name);
        return out;
    }
    QString err;
    const QList<MarketPlugin> parsed =
        PluginMarket::parse_feed(json, &err, raw_url, QString());   // 社区来源不走镜像
    if (!err.isEmpty()) {
        if (dropped) *dropped << QStringLiteral("*@%1: %2").arg(repo.full_name, err);
        return out;
    }
    for (MarketPlugin p : parsed) {
        if (!plugin_name_is_safe(p.name)) {
            if (dropped)
                *dropped << QStringLiteral("%1@%2: unsafe name").arg(p.name, repo.full_name);
            continue;
        }
        // 社区条目:只留可校验的版本(sha256 合法 + https 包地址)
        QList<MarketVersion> kept;
        for (const MarketVersion& v : p.versions)
            if (PluginMarket::is_sha256_hex(v.sha256) && is_https_url(v.url))
                kept.append(v);
        if (kept.isEmpty()) {
            if (dropped)
                *dropped << QStringLiteral("%1@%2: no version with valid sha256 and https url")
                                .arg(p.name, repo.full_name);
            continue;
        }
        p.versions = kept;
        p.origin = MarketOrigin::Unofficial;
        p.repo_url = repo.html_url;
        // 署名一律为仓库 owner:包自述的 author 可冒充,不予采信
        p.author = repo.owner;
        if (!p.readme_url.isEmpty() && !is_https_url(p.readme_url)) p.readme_url.clear();
        out.append(p);
    }
    return out;
}

QString market_discovery::entry_key(const MarketPlugin& p) {
    const QString repo = PluginMarket::origin_repo_of(p);
    return (repo.isEmpty() ? QStringLiteral("official") : repo.toLower()) +
           QLatin1Char('#') + p.name;
}

QList<MarketPlugin> market_discovery::merge(const QList<MarketPlugin>& official,
                                            const QList<MarketPlugin>& unofficial,
                                            QStringList* dropped) {
    QList<MarketPlugin> out = official;
    QSet<QString> official_names;
    QSet<QString> keys;
    for (const MarketPlugin& p : official) {
        official_names.insert(p.name);
        keys.insert(entry_key(p));
    }
    for (const MarketPlugin& p : unofficial) {
        // 官方同名:隐藏社区条目(官方优先);社区之间同名按来源仓库并列(键不同)
        QString why;
        if (official_names.contains(p.name))
            why = QStringLiteral("shadowed by official feed");
        else if (keys.contains(entry_key(p)))
            why = QStringLiteral("duplicate name in the same repo");
        if (!why.isEmpty()) {
            const QString line = QStringLiteral("%1@%2: %3")
                                     .arg(p.name, PluginMarket::origin_repo_of(p), why);
            qInfo("[market] topic: drop %s", qPrintable(line));
            if (dropped) *dropped << line;
            continue;
        }
        keys.insert(entry_key(p));
        out.append(p);
    }
    return out;
}

QString market_discovery::default_catalog_url() {
    return QString::fromLatin1(kOfficialCatalog);
}

QStringList market_discovery::catalog_urls() {
    const QString env = qEnvironmentVariable("BPLC_MARKET_CATALOG").trimmed();
    if (env.compare(QStringLiteral("off"), Qt::CaseInsensitive) == 0) return {};
    QStringList out;
    if (!env.isEmpty()) out << env;
    if (!out.contains(default_catalog_url())) out << default_catalog_url();
    return out;
}

bool market_discovery::is_official_catalog_url(const QString& url) {
    return url == default_catalog_url();
}

QString market_discovery::anchor_url_error() {
    const QString env = qEnvironmentVariable("BPLC_MARKET_ANCHOR_URL").trimmed();
    if (env.isEmpty() ||
        env.compare(QStringLiteral("off"), Qt::CaseInsensitive) == 0)
        return QString();
    const QUrl url(env);
    if (url.isValid() &&
        url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) == 0 &&
        !url.host().isEmpty() && url.userInfo().isEmpty())
        return QString();
    return trl::L("官方校验地址被拒绝（只允许 https）：%1，未锚定校验")
        .arg(env);
}

QString market_discovery::anchor_url() {
    const QString env = qEnvironmentVariable("BPLC_MARKET_ANCHOR_URL").trimmed();
    if (env.compare(QStringLiteral("off"), Qt::CaseInsensitive) == 0) return QString();
    if (env.isEmpty()) return QString::fromLatin1(kAnchorManifest);
    // 强制 https:明文/畸形覆盖地址拒绝(原因见 anchor_url_error)
    return anchor_url_error().isEmpty() ? env : QString();
}

QString market_discovery::sha256_hex(const QByteArray& body) {
    return QString::fromLatin1(
        QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex());
}

bool market_discovery::parse_anchor_manifest(const QByteArray& json,
                                             MarketAnchorManifest* out,
                                             QString* err) {
    auto fail = [err](const QString& why) {
        if (err) *err = trl::L("官方校验清单无效：%1").arg(why);
        return false;
    };
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("not a JSON object"));
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt(-1) != 1)
        return fail(QStringLiteral("unsupported version"));
    MarketAnchorManifest m;
    m.generated_at = root.value(QStringLiteral("generated_at")).toString();
    auto section = [&root, &fail](const char* name, QString* url, QString* sha,
                                  QString* prev_sha) {
        const QJsonValue v = root.value(QLatin1String(name));
        if (!v.isObject()) return fail(QStringLiteral("missing %1").arg(QLatin1String(name)));
        const QJsonObject o = v.toObject();
        *url = o.value(QStringLiteral("url")).toString();
        const QJsonValue sv = o.value(QStringLiteral("sha256"));
        if (sv.isNull() || sv.isUndefined()) {
            sha->clear();   // 未发布:不锚定,回落现状并明示
            return true;
        }
        if (!sv.isString()) return fail(QStringLiteral("%1 sha256 not a string").arg(QLatin1String(name)));
        *sha = sv.toString().trimmed().toLower();
        if (!PluginMarket::is_sha256_hex(*sha))
            return fail(QStringLiteral("%1 sha256 malformed").arg(QLatin1String(name)));
        const QJsonValue pv = o.value(QStringLiteral("prev_sha256"));
        if (!pv.isNull() && !pv.isUndefined()) {
            if (!pv.isString())
                return fail(QStringLiteral("%1 prev_sha256 not a string")
                                .arg(QLatin1String(name)));
            *prev_sha = pv.toString().trimmed().toLower();
            if (!PluginMarket::is_sha256_hex(*prev_sha))
                return fail(QStringLiteral("%1 prev_sha256 malformed")
                                .arg(QLatin1String(name)));
        }
        return true;
    };
    if (!section("feed", &m.feed_url, &m.feed_sha256, &m.feed_prev_sha256))
        return false;
    if (!section("community", &m.community_url, &m.community_sha256,
                 &m.community_prev_sha256))
        return false;
    if (out) *out = m;
    return true;
}

namespace {
/// 对照官方清单校验一份下载字节:清单未发布该文件、或清单 url 与实际请求地址
/// 不一致(清单指向另一文件)时不锚定;已发布且地址一致时必须逐字节对上。
bool sha_matches(const QString& actual, const QString& current,
                 const QString& prev) {
    return actual == current || (!prev.isEmpty() && actual == prev);
}

MarketAnchorState check_anchor(const QString& expected_sha,
                               const QString& prev_sha,
                               const QString& manifest_url,
                               const QString& actual_url, const QByteArray& body,
                               QString* actual_sha) {
    if (expected_sha.isEmpty() || manifest_url != actual_url)
        return MarketAnchorState::Unanchored;
    const QString actual = market_discovery::sha256_hex(body);
    if (actual_sha) *actual_sha = actual;
    return sha_matches(actual, expected_sha, prev_sha)
               ? MarketAnchorState::Verified
               : MarketAnchorState::Mismatch;
}

/// 记录一方未锚定原因(状态行按方展示;anchor_error 只作汇总,finish 时重算)
void set_official_unanchored(MarketLoadResult& r, const QString& why) {
    r.official_anchor_error = why;
    if (r.anchor_error.isEmpty()) r.anchor_error = why;
}
void set_community_unanchored(MarketLoadResult& r, const QString& why) {
    r.community_anchor_error = why;
    if (r.anchor_error.isEmpty()) r.anchor_error = why;
}

/// 本轮官方清单是否已发布该文件且地址一致(可用于缓存复核对照)
bool manifest_published_for(bool fetched, const QString& manifest_sha,
                            const QString& manifest_url,
                            const QString& file_url) {
    return fetched && !manifest_sha.isEmpty() && manifest_url == file_url;
}
}  // namespace

QStringList market_discovery::anchor_status_notes(const MarketLoadResult& r) {
    QStringList notes;
    // 官方列表:只说官方列表,不概括社区来源
    if (r.official_anchor == MarketAnchorState::Mismatch)
        // 带期望/实际/来源原文,界面可见,不只给笼统结论
        notes << (r.official_error.isEmpty()
                      ? trl::L("官方列表校验不一致，已拒绝该文件")
: trl::L("官方列表校验不一致，已拒绝该文件") +
                            QStringLiteral(" (") + r.official_error +
                            QLatin1Char(')'));
    else if (r.official_anchor == MarketAnchorState::Verified)
        notes << trl::L(r.official_tier == MarketTier::Cache
                            ? "官方列表校验已锚定（缓存复核）"
                            : "官方列表校验已锚定");
    else
        notes << (r.official_anchor_error.isEmpty()
                      ? trl::L("官方列表未锚定校验")
                      : r.official_anchor_error);
    // 社区来源:自定义目录/实时搜索/缓存/会话各自明示,不得借官方已锚定概括,
    // 也不得在未取清单失败时误报服务不可达
    if (r.catalog_anchor == MarketAnchorState::Mismatch) {
        notes << (r.catalog_error.isEmpty()
                      ? trl::L("社区聚合目录校验不一致，已拒绝该文件")
: trl::L("社区聚合目录校验不一致，已拒绝该文件") +
                            QStringLiteral(" (") + r.catalog_error +
                            QLatin1Char(')'));
        return notes;
    }
    switch (r.topic_source) {
    case MarketTopicSource::Catalog:
        if (r.catalog_custom ||
            (!r.catalog_url.isEmpty() && !is_official_catalog_url(r.catalog_url)))
            notes << trl::L("社区插件来自自定义聚合目录，未经官方校验锚定");
        else if (r.catalog_anchor == MarketAnchorState::Verified)
            notes << trl::L("社区聚合目录校验已锚定");
        else
            notes << (r.community_anchor_error.isEmpty()
                          ? trl::L("社区聚合目录未锚定校验")
                          : r.community_anchor_error);
        break;
    case MarketTopicSource::Live:
        notes << trl::L("社区插件来自实时搜索，未经官方校验锚定");
        break;
    case MarketTopicSource::Cache:
        if (r.topic_cache_anchored &&
            r.catalog_anchor == MarketAnchorState::Verified)
            notes << trl::L("社区插件缓存校验已锚定（缓存复核）");
        else
            notes << (r.community_anchor_error.isEmpty()
                          ? trl::L("社区插件来自缓存，未锚定校验")
                          : r.community_anchor_error);
        break;
    case MarketTopicSource::Session:
        notes << trl::L("社区插件为本会话上次结果，未在本轮锚定校验");
        break;
    case MarketTopicSource::None:
        break;
    }
    return notes;
}

bool market_discovery::parse_catalog(const QByteArray& json, const QString& topic,
                                     qint64 now_secs, QList<MarketTopicRepo>* repos,
                                     QList<QByteArray>* feeds, QString* err) {
    auto fail = [err](const QString& why) {
        if (err) *err = trl::L("聚合目录无效：%1").arg(why);
        return false;
    };
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
        return fail(QStringLiteral("not a JSON object"));
    const QJsonObject root = doc.object();
    if (root.value(QStringLiteral("version")).toInt(-1) != kCatalogFormat)
        return fail(QStringLiteral("unsupported version"));
    if (root.value(QStringLiteral("topic")).toString() != topic)
        return fail(QStringLiteral("topic mismatch"));
    const QDateTime gen = QDateTime::fromString(
        root.value(QStringLiteral("generated")).toString(), Qt::ISODate);
    if (!gen.isValid()) return fail(QStringLiteral("missing generated time"));
    const qint64 age = now_secs - gen.toSecsSinceEpoch();
    if (age > kCatalogMaxAgeSecs) return fail(QStringLiteral("stale (older than 48 h)"));
    if (age < -kCatalogMaxSkewSecs) return fail(QStringLiteral("generated in the future"));
    const QJsonArray items = root.value(QStringLiteral("plugins")).toArray();
    if (items.isEmpty()) return fail(QStringLiteral("empty"));

    struct Item { MarketTopicRepo repo; QByteArray feed; };
    QList<Item> ok;
    QSet<QString> seen;
    for (const QJsonValue& iv : items) {
        const QJsonObject o = iv.toObject();
        const QStringList seg = o.value(QStringLiteral("repo")).toString().split(QLatin1Char('/'));
        if (seg.size() != 2) continue;
        MarketTopicRepo r;
        r.owner = seg[0];
        r.name = seg[1];
        r.default_branch = o.value(QStringLiteral("default_branch")).toString();
        // 与实时发现同一规则:owner/name/branch 白名单,owner 字段须与 repo 一致
        if (!valid_owner(r.owner) || !valid_repo_name(r.name) ||
            !valid_branch(r.default_branch) ||
            o.value(QStringLiteral("owner")).toString().compare(r.owner, Qt::CaseInsensitive) != 0) {
            qWarning("[market] catalog: skip entry with unsafe repo/owner/branch");
            continue;
        }
        r.full_name = r.owner + QLatin1Char('/') + r.name;
        if (is_official_repo(r.full_name) || seen.contains(r.full_name.toLower())) continue;
        // 来源地址必须由 repo 推出,不采信目录里任意写的地址
        if (o.value(QStringLiteral("source")).toString() != raw_market_url(r)) {
            qWarning("[market] catalog: skip %s, source not derived from repo",
                     qPrintable(r.full_name));
            continue;
        }
        if (!o.value(QStringLiteral("entries")).isArray()) continue;
        seen.insert(r.full_name.toLower());
        r.html_url = QStringLiteral("https://github.com/") + r.full_name;
        r.stars = qMax(0, o.value(QStringLiteral("stars")).toInt());
        r.pushed = o.value(QStringLiteral("pushed")).toString();
        const QJsonObject feed{{QStringLiteral("version"), 1},
                               {QStringLiteral("plugins"), o.value(QStringLiteral("entries"))}};
        ok.append(Item{r, QJsonDocument(feed).toJson(QJsonDocument::Compact)});
    }
    if (ok.isEmpty()) return fail(QStringLiteral("no valid repository"));
    std::stable_sort(ok.begin(), ok.end(),
                     [](const Item& a, const Item& b) { return a.repo.stars > b.repo.stars; });
    if (ok.size() > kTopicMaxRepos) ok = ok.mid(0, kTopicMaxRepos);
    for (const Item& it : ok) {
        if (repos) repos->append(it.repo);
        if (feeds) feeds->append(it.feed);
    }
    return true;
}

QString market_discovery::cache_dir() {
    const QByteArray env = qgetenv("BPLC_MARKET_CACHE_DIR");
    if (!env.isEmpty()) return QString::fromLocal8Bit(env);
    // 与插件公共环境变量 BPLC_DATA_DIR 同一位置(见 common/plugin_env.h)
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
           QStringLiteral("/market-cache");
}

bool market_discovery::write_cache(const QString& dir, const QString& file_name,
                                   const QByteArray& data, QString* err) {
    if (!QDir().mkpath(dir)) {
        if (err) *err = QStringLiteral("cannot create %1").arg(dir);
        return false;
    }
    // QSaveFile:写临时文件,commit 时原子改名,中途崩溃不留半截缓存
    QSaveFile f(QDir(dir).filePath(file_name));
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

QByteArray market_discovery::read_cache(const QString& dir, const QString& file_name) {
    QFile f(QDir(dir).filePath(file_name));
    if (!f.open(QIODevice::ReadOnly)) return {};
    // topic 缓存最多 kTopicMaxRepos 个 ≤1 MiB 的 feed;超出视为异常文件不读
    if (f.size() > (kTopicMaxRepos + 1) * kMaxRepoFeedBytes) return {};
    return f.readAll();
}

QByteArray market_discovery::embedded_feed() {
    QFile f(QString::fromLatin1(kEmbeddedFeed));
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}

// ============================== MarketLoader ==============================

/// 一轮加载的状态(按值共享给异步回调;generation 不符即作废)
struct MarketLoader::Run {
    quint64 gen = 0;
    QStringList catalogs;   ///< 依次尝试的聚合目录地址
    QString feed_url;
    bool    force = false;
    QString cache_dir;
    QString topic;
    QString mirror_prefix;
    MarketAnchorManifest anchor;   ///< 官方校验清单(anchor_fetched 时有效)
    bool    anchor_fetched = false;
    QByteArray catalog_body;       ///< 命中的聚合目录原始字节(缓存标记用)
    QString catalog_hit_url;       ///< 命中的聚合目录地址
    bool    official_cache_rejected = false;  ///< 官方缓存标记复核失败已拒用
    MarketLoadResult result;
    QList<MarketPlugin> official;
    QList<MarketPlugin> unofficial;
    // topic 远端
    QList<MarketTopicRepo> repos;
    int next = 0;
    int in_flight = 0;
    int done = 0;
    QVector<QList<MarketPlugin>> per_repo;
    QVector<QJsonObject> cache_entries;
    QStringList dropped;
};

MarketLoader::MarketLoader(QObject* parent) : QObject(parent) {
    qRegisterMetaType<MarketLoadResult>("MarketLoadResult");
}

MarketLoader::~MarketLoader() = default;

QString MarketLoader::effective_cache_dir() const {
    return cache_dir_override.isEmpty() ? market_discovery::cache_dir()
                                        : cache_dir_override;
}

MarketFetchFn MarketLoader::default_fetcher() {
    if (!m_nam) m_nam = new QNetworkAccessManager(this);
    QPointer<MarketLoader> self(this);
    return [self](const QString& url,
                  std::function<void(const MarketFetchResult&)> done) {
        if (!self) return;
        if (!PluginMarket::is_allowed_text_url(url)) {
            QMetaObject::invokeMethod(self, [done]() {
                MarketFetchResult r;
                r.error = trl::L("不支持的链接类型");
                done(r);
            }, Qt::QueuedConnection);
            return;
        }
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("BPLC_STA_Monitor/") +
                          QCoreApplication::applicationVersion());
        if (QUrl(url).host() == QStringLiteral("api.github.com")) {
            req.setRawHeader("Accept", "application/vnd.github+json");
            req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
        }
        req.setTransferTimeout(20000);
        QNetworkReply* rep = self->m_nam->get(req);
        // 聚合目录(最多 50 个仓库的 feed 合在一起)上限放宽到 8 MiB;其余 1 MiB
        const bool catalog = url.endsWith(QStringLiteral("/community.json")) ||
                             market_discovery::catalog_urls().contains(url);
        netcap::cap_reply_size(rep, catalog ? market_discovery::kMaxCatalogBytes
                                            : market_discovery::kMaxRepoFeedBytes);
        QObject::connect(rep, &QNetworkReply::finished, self, [rep, done]() {
            rep->deleteLater();
            MarketFetchResult r;
            r.http_status =
                rep->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (netcap::size_exceeded(rep)) {
                r.error = trl::L("文本超出大小上限");
                done(r);
                return;
            }
            r.body = rep->readAll();
            if (rep->error() != QNetworkReply::NoError) {
                r.error = rep->errorString();
                r.rate_limited = market_discovery::is_rate_limited(
                    r.http_status, rep->rawHeader("x-ratelimit-remaining"), r.body);
                r.rate_reset = QString::fromLatin1(rep->rawHeader("x-ratelimit-reset"));
                if (r.rate_limited) r.error = trl::L("GitHub 接口限流");
                done(r);
                return;
            }
            r.ok = true;
            done(r);
        });
    };
}

MarketFetchFn MarketLoader::default_official_fetcher() {
    MarketFetchFn plain = default_fetcher();
    QPointer<MarketLoader> self(this);
    return [self, plain](const QString& url,
                         std::function<void(const MarketFetchResult&)> done) {
        if (!self) return;
        // 与应用更新同一镜像策略(mirror_mode/mirror_list)
        auto* resolver = new UpdateMirrorResolver(self);
        QObject::connect(resolver, &UpdateMirrorResolver::resolved, self,
                         [resolver, plain, done](const QString& effective_url,
                                                 const QString& mirror_prefix) {
            resolver->deleteLater();
            plain(effective_url, [done, mirror_prefix](const MarketFetchResult& r0) {
                MarketFetchResult r = r0;
                r.mirror_prefix = mirror_prefix;
                done(r);
            });
        });
        resolver->resolve(url, QStringLiteral("plugins"));
    };
}

void MarketLoader::load(const QString& feed_url, bool force_remote) {
    if (!fetcher) fetcher = default_fetcher();
    if (!official_fetcher) official_fetcher = default_official_fetcher();
    auto run = std::make_shared<Run>();
    run->gen = ++m_generation;
    run->feed_url = feed_url;
    run->force = force_remote;
    run->cache_dir = effective_cache_dir();
    run->topic = topic_overridden ? topic_override.trimmed()
                                  : market_discovery::default_topic();
    run->result.topic = run->topic;
    m_max_in_flight = 0;
    load_anchor(run);
}

/// 先取官方校验清单(直连官方服务器,永不走镜像),再下 feed/聚合目录比对;
/// 服务器不可达/未发布/已关闭只记录未锚定原因,回落现状,不阻塞加载。
void MarketLoader::load_anchor(const std::shared_ptr<Run>& run) {
    const QString anchor_err = market_discovery::anchor_url_error();
    if (!anchor_err.isEmpty()) {
        // 覆盖地址非 https:拒绝拉取并明示,不静默当作已关闭/不可达
        set_official_unanchored(run->result, anchor_err);
        set_community_unanchored(run->result, anchor_err);
        qWarning("[market] anchor: %s", qPrintable(anchor_err));
        load_official(run);
        return;
    }
    const QString url = market_discovery::anchor_url();
    if (url.isEmpty()) {
        set_official_unanchored(run->result, trl::L("官方校验已关闭，官方列表未锚定校验"));
        set_community_unanchored(run->result, trl::L("官方校验已关闭，社区插件未锚定校验"));
        qInfo("[market] anchor: disabled, unanchored");
        load_official(run);
        return;
    }
    if (QUrl(run->feed_url).scheme().toLower() != QStringLiteral("https")) {
        // 本地 file:// 等开发 feed 不与官方清单比对
        set_official_unanchored(run->result,
                                trl::L("官方校验清单与官方列表地址不一致，未锚定校验"));
        set_community_unanchored(run->result,
                                 trl::L("官方校验未启用，社区插件未锚定校验"));
        load_official(run);
        return;
    }
    QPointer<MarketLoader> self(this);
    fetcher(url, [self, run, url](const MarketFetchResult& r) {
        if (!self || run->gen != self->m_generation) return;
        QString err = r.error;
        if (r.ok && market_discovery::parse_anchor_manifest(r.body, &run->anchor, &err)) {
            run->anchor_fetched = true;
            // 逐文件看发布状态:一方已发布不掩盖另一方未发布
            if (run->anchor.feed_sha256.isEmpty())
                set_official_unanchored(run->result,
                                        trl::L("官方校验清单未发布，官方列表未锚定校验"));
            if (run->anchor.community_sha256.isEmpty())
                set_community_unanchored(
                    run->result,
                    trl::L("官方校验清单未发布社区目录校验，社区插件未锚定校验"));
            qInfo("[market] anchor: manifest %s generated_at=%s feed_sha256=%s community_sha256=%s",
                  qPrintable(url), qPrintable(run->anchor.generated_at),
                  run->anchor.feed_sha256.isEmpty() ? "(unpublished)" : qPrintable(run->anchor.feed_sha256),
                  run->anchor.community_sha256.isEmpty() ? "(unpublished)" : qPrintable(run->anchor.community_sha256));
        } else {
            if (err.isEmpty()) err = QStringLiteral("fetch failed");
            set_official_unanchored(run->result,
                                    trl::L("官方校验服务不可达，官方列表未锚定校验"));
            set_community_unanchored(run->result,
                                     trl::L("官方校验服务不可达，社区插件未锚定校验"));
            qWarning("[market] anchor: %s unreachable/invalid (%s), unanchored fallback",
                     qPrintable(url), qPrintable(err));
        }
        self->load_official(run);
    });
}

void MarketLoader::load_official(const std::shared_ptr<Run>& run) {
    QPointer<MarketLoader> self(this);
    official_fetcher(run->feed_url, [self, run](const MarketFetchResult& r) {
        if (!self || run->gen != self->m_generation) return;
        QString err = r.error;
        if (r.ok && run->anchor_fetched) {
            // 官方校验锚定:清单已发布且地址一致时,下载字节必须对上清单值
            QString actual;
            const MarketAnchorState st = check_anchor(
                run->anchor.feed_sha256, run->anchor.feed_prev_sha256,
                run->anchor.feed_url, run->feed_url,
                r.body, &actual);
            if (st == MarketAnchorState::Mismatch) {
                // 硬失败:拒用该文件,不回落镜像自带校验和、也不用磁盘缓存
                // (缓存可能来自锚定前的镜像);只剩编译进来的内置副本。
                const QString source = r.mirror_prefix.isEmpty()
                                           ? run->feed_url
                                           : r.mirror_prefix + run->feed_url;
                run->mirror_prefix = r.mirror_prefix;  // 前缀只是传输,目录另有锚定
                run->result.official_anchor = MarketAnchorState::Mismatch;
                set_official_unanchored(run->result,
                                        trl::L("官方列表校验不一致，已拒绝该文件"));
                run->result.official_error =
                    trl::L("官方校验不一致：期望 %1，实际 %2，来源 %3")
                        .arg(run->anchor.feed_sha256, actual, source);
                qWarning("[market] anchor: official feed MISMATCH expected=%s actual=%s source=%s, rejected",
                         qPrintable(run->anchor.feed_sha256), qPrintable(actual),
                         qPrintable(source));
                self->official_embedded(run);
                return;
            }
            if (st == MarketAnchorState::Verified) {
                run->result.official_anchor = MarketAnchorState::Verified;
                run->result.official_anchor_error.clear();
                qInfo("[market] anchor: official feed verified sha256=%s", qPrintable(actual));
            } else {
                set_official_unanchored(
                    run->result, run->anchor.feed_sha256.isEmpty()
                                     ? trl::L("官方校验清单未发布，官方列表未锚定校验")
                                     : trl::L("官方校验清单与官方列表地址不一致，未锚定校验"));
            }
        }
        if (r.ok) {
            QString perr;
            QList<MarketPlugin> list;
            if (looks_like_feed(r.body))
                list = PluginMarket::parse_feed(r.body, &perr, run->feed_url,
                                                r.mirror_prefix);
            else
                perr = trl::L("插件列表格式无效");
            if (perr.isEmpty()) {
                run->official = list;
                run->mirror_prefix = r.mirror_prefix;
                run->result.official_tier = MarketTier::Remote;
                // 远端成功即刷新缓存(包一层元信息,feed 原样保存);另存原始
                // 字节、其 SHA-256 与下载时锚定状态,回落用缓存时复核标记
                const QJsonObject wrap{
                    {QStringLiteral("format"), kCacheFormat},
                    {QStringLiteral("fetched_at"),
                     double(QDateTime::currentSecsSinceEpoch())},
                    {QStringLiteral("source"), run->feed_url},
                    {QStringLiteral("mirror_prefix"), r.mirror_prefix},
                    {QStringLiteral("feed_anchor"),
                     run->result.official_anchor == MarketAnchorState::Verified
                         ? QStringLiteral("verified")
                         : QStringLiteral("unanchored")},
                    {QStringLiteral("feed_sha256"),
                     market_discovery::sha256_hex(r.body)},
                    {QStringLiteral("feed_bytes_b64"),
                     QString::fromLatin1(r.body.toBase64())},
                    {QStringLiteral("feed"), QJsonDocument::fromJson(r.body).object()}};
                QString werr;
                if (!market_discovery::write_cache(
                        run->cache_dir, QString::fromLatin1(kOfficialCacheFile),
                        QJsonDocument(wrap).toJson(QJsonDocument::Compact), &werr))
                    qWarning("[market] official cache write failed: %s", qPrintable(werr));
                self->load_topic(run);
                return;
            }
            err = perr;
        }
        run->result.official_error = err;
        // 远端字节即便锚定通过,解析失败后展示的也不是它:先撤销已锚定,
        // 缓存复核通过时再置回,未锚定缓存不得冒充已锚定
        run->result.official_anchor = MarketAnchorState::Unanchored;
        if (run->result.official_anchor_error.isEmpty())
            set_official_unanchored(run->result,
                                    trl::L("官方列表未远端下载，未锚定校验"));
        qWarning("[market] official feed remote failed (%s), falling back",
                 qPrintable(err));
        // 回落 1:磁盘缓存。带标记的缓存只用标记的原始字节并复核:
        // 字节与标记 SHA-256 不一致即拒用该缓存;与本轮清单对照通过,
        // 或下载时已锚定且本轮清单不矛盾,才可显示已锚定。无标记的
        // 旧缓存照常可用,一律按未锚定明示。
        const QJsonObject c = read_cache_object(run->cache_dir, kOfficialCacheFile);
        if (c.value(QStringLiteral("feed")).isObject()) {
            const bool marked = c.contains(QStringLiteral("feed_anchor"));
            QByteArray feed;
            bool anchored = false;
            QString cache_reason;
            bool cache_usable = true;
            if (marked) {
                feed = QByteArray::fromBase64(
                    c.value(QStringLiteral("feed_bytes_b64")).toString().toLatin1());
                const QString sha = market_discovery::sha256_hex(feed);
                if (feed.isEmpty() ||
                    sha != c.value(QStringLiteral("feed_sha256")).toString()) {
                    cache_usable = false;
                    run->official_cache_rejected = true;
                    set_official_unanchored(
                        run->result,
                        trl::L("官方列表缓存校验标记不一致，已拒绝该缓存，未锚定校验"));
                    qWarning("[market] anchor: official cache mark mismatch, cache rejected");
                } else {
                    const bool published = manifest_published_for(
                        run->anchor_fetched, run->anchor.feed_sha256,
                        run->anchor.feed_url, run->feed_url);
                    const bool manifest_ok =
                        published && sha_matches(sha, run->anchor.feed_sha256,
                                                 run->anchor.feed_prev_sha256);
                    const bool manifest_bad = published && !manifest_ok;
                    anchored = c.value(QStringLiteral("source")).toString() ==
                                   run->feed_url &&
                               (manifest_ok ||
                                (c.value(QStringLiteral("feed_anchor")).toString() ==
                                     QStringLiteral("verified") &&
                                 !manifest_bad));
                    cache_reason = manifest_bad
                        ? trl::L("官方列表缓存与当前官方校验清单不一致，未锚定校验")
                        : trl::L("官方列表来自缓存，未锚定校验");
                }
            } else {
                feed = QJsonDocument(c.value(QStringLiteral("feed")).toObject()).toJson();
                cache_reason = trl::L("官方列表来自旧缓存（无校验标记），未锚定校验");
            }
            QString perr;
            // source 固定为本次请求的官方地址,不取缓存文件里的值(缓存可被本地改写)
            const QString src = run->feed_url;
            const QString mp = c.value(QStringLiteral("mirror_prefix")).toString();
            const QList<MarketPlugin> list =
                cache_usable ? PluginMarket::parse_feed(feed, &perr, src, mp)
                             : QList<MarketPlugin>();
            if (cache_usable && perr.isEmpty() && looks_like_feed(feed)) {
                run->official = list;
                run->mirror_prefix = mp;
                run->result.official_tier = MarketTier::Cache;
                if (anchored) {
                    run->result.official_anchor = MarketAnchorState::Verified;
                    run->result.official_anchor_error.clear();
                } else {
                    set_official_unanchored(run->result, cache_reason);
                }
                self->load_topic(run);
                return;
            }
        }
        // 回落 2:编译进来的内置副本
        self->official_embedded(run);
    });
}

/// 内置副本(source 记为官方默认地址,来源标签仍显示官方市场);
/// 远端/缓存都不可用、或锚定校验不一致硬失败时用它。
void MarketLoader::official_embedded(const std::shared_ptr<Run>& run) {
    const QByteArray emb = market_discovery::embedded_feed();
    QString perr;
    const QList<MarketPlugin> list = PluginMarket::parse_feed(
        emb, &perr,
        QStringLiteral("https://raw.githubusercontent.com/aron566/"
                       "BPLC_Plugin_Market/main/market.json"));
    if (!emb.isEmpty() && perr.isEmpty()) {
        run->official = list;
        run->result.official_tier = MarketTier::Embedded;
    } else {
        run->result.official_tier = MarketTier::None;
    }
    if (run->result.official_anchor != MarketAnchorState::Mismatch &&
        !run->official_cache_rejected) {
        run->result.official_anchor = MarketAnchorState::Unanchored;
        set_official_unanchored(run->result,
                                trl::L("官方列表为内置副本，未锚定校验"));
    }
    load_topic(run);
}

void MarketLoader::load_topic(const std::shared_ptr<Run>& run) {
    if (run->topic.isEmpty()) {
        run->result.topic_tier = MarketTier::Disabled;
        finish(run);
        return;
    }
    if (!market_discovery::is_valid_topic(run->topic)) {
        qWarning("[market] invalid topic \"%s\", community discovery disabled",
                 qPrintable(run->topic));
        run->result.topic_tier = MarketTier::Disabled;
        run->result.topic_error = trl::L("无效的 topic：%1").arg(run->topic);
        finish(run);
        return;
    }
    // 1. 聚合目录(官方仓库 dist/community.json);BPLC_MARKET_CATALOG=off 跳过
    run->catalogs = market_discovery::catalog_urls();
    if (run->catalogs.isEmpty()) run->result.catalog_error = QStringLiteral("off");
    try_catalog(run, 0);
}

void MarketLoader::try_catalog(const std::shared_ptr<Run>& run, int index) {
    if (index >= run->catalogs.size()) {
        load_topic_live(run);   // 2. 聚合目录都不可用 → 实时 GitHub 搜索
        return;
    }
    const QString url = run->catalogs[index];
    // 镜像只用于官方仓库的聚合目录(与官方 feed 同一前缀);自定义地址原样请求
    const QString fetch_url = market_discovery::is_official_catalog_url(url)
                                  ? PluginMarket::resolve_market_url(url, run->mirror_prefix)
                                  : url;
    QPointer<MarketLoader> self(this);
    fetcher(fetch_url, [self, run, index, url, fetch_url](const MarketFetchResult& r) {
        if (!self || run->gen != self->m_generation) return;
        if (r.ok && run->anchor_fetched &&
            market_discovery::is_official_catalog_url(url)) {
            // 官方校验锚定:聚合目录字节须对上清单值(来源直连/镜像不限);
            // 自定义前插目录不锚定,沿用现状并如实标注。社区包 sha256
            // 在目录内,仅当目录锚定成功时信任链才闭合。
            QString actual;
            const MarketAnchorState st = check_anchor(
                run->anchor.community_sha256,
                run->anchor.community_prev_sha256,
                run->anchor.community_url, url,
                r.body, &actual);
            if (st == MarketAnchorState::Mismatch) {
                // 硬失败:目录拒用,不回落实时搜索/缓存(防镜像整表改写后
                // 静默换源掩盖篡改),社区条目本轮为空并明示原因。
                run->result.catalog_anchor = MarketAnchorState::Mismatch;
                set_community_unanchored(
                    run->result, trl::L("社区聚合目录校验不一致，已拒绝该文件"));
                run->result.catalog_error =
                    trl::L("官方校验不一致：期望 %1，实际 %2，来源 %3")
                        .arg(run->anchor.community_sha256, actual, fetch_url);
                run->result.topic_error = run->result.catalog_error;
                run->result.topic_tier = MarketTier::None;
                qWarning("[market] anchor: community catalog MISMATCH expected=%s actual=%s source=%s, rejected",
                         qPrintable(run->anchor.community_sha256), qPrintable(actual),
                         qPrintable(fetch_url));
                self->finish(run);
                return;
            }
            if (st == MarketAnchorState::Verified) {
                run->result.catalog_anchor = MarketAnchorState::Verified;
                run->result.community_anchor_error.clear();
                qInfo("[market] anchor: community catalog verified sha256=%s",
                      qPrintable(actual));
            } else {
                set_community_unanchored(
                    run->result,
                    run->anchor.community_sha256.isEmpty()
                        ? trl::L("官方校验清单未发布社区目录校验，社区插件未锚定校验")
                        : trl::L("官方校验清单与社区目录地址不一致，未锚定校验"));
            }
        }
        QString err = r.error;
        QList<MarketTopicRepo> repos;
        QList<QByteArray> feeds;
        if (r.ok &&
            market_discovery::parse_catalog(r.body, run->topic,
                                            QDateTime::currentSecsSinceEpoch(), &repos,
                                            &feeds, &err)) {
            QJsonArray entries;
            for (int i = 0; i < repos.size(); ++i) {
                const MarketTopicRepo& repo = repos[i];
                run->unofficial += market_discovery::parse_unofficial(
                    feeds[i], repo, market_discovery::raw_market_url(repo), &run->dropped);
                entries.append(QJsonObject{
                    {QStringLiteral("owner"), repo.owner},
                    {QStringLiteral("name"), repo.name},
                    {QStringLiteral("default_branch"), repo.default_branch},
                    {QStringLiteral("stars"), repo.stars},
                    {QStringLiteral("feed"), QJsonDocument::fromJson(feeds[i]).object()}});
            }
            run->result.catalog_url = url;
            run->result.catalog_custom =
                !market_discovery::is_official_catalog_url(url);
            if (run->result.catalog_custom) {
                // 自定义目录不经官方清单:如实标注,不误报校验服务不可达
                run->result.catalog_anchor = MarketAnchorState::Unanchored;
                set_community_unanchored(
                    run->result,
                    trl::L("社区插件来自自定义聚合目录，未经官方校验锚定"));
            }
            run->catalog_body = r.body;
            run->catalog_hit_url = url;
            run->result.catalog_error.clear();
            run->result.topic_repo_count = repos.size();
            run->result.topic_tier = MarketTier::Remote;
            run->result.topic_source = MarketTopicSource::Catalog;
            self->m_last_topic = run->unofficial;
            self->write_topic_cache(run, entries, QStringLiteral("catalog"));
            self->finish(run);
            return;
        }
        if (err.isEmpty()) err = QStringLiteral("fetch failed");
        // 本次目录未被采用:撤销其锚定结论,后续来源各自标注
        run->result.catalog_anchor = MarketAnchorState::Unanchored;
        run->result.catalog_custom = false;
        run->result.catalog_error = err;
        qWarning("[market] catalog %s unusable (%s), trying next source",
                 qPrintable(url), qPrintable(err));
        self->try_catalog(run, index + 1);
    });
}

void MarketLoader::load_topic_live(const std::shared_ptr<Run>& run) {
    // 未强制刷新且缓存在 TTL 内:直接用缓存,不打 GitHub API(匿名 10 次/分钟)
    if (!run->force) {
        const QJsonObject c = read_cache_object(run->cache_dir, kTopicCacheFile);
        const qint64 age = QDateTime::currentSecsSinceEpoch() -
                           qint64(c.value(QStringLiteral("fetched_at")).toDouble());
        if (!c.isEmpty() && c.value(QStringLiteral("topic")).toString() == run->topic &&
            age >= 0 && age < topic_ttl_secs) {
            topic_from_cache_or_keep(run, QString(), false);
            return;
        }
    }
    QPointer<MarketLoader> self(this);
    fetcher(market_discovery::search_url(run->topic),
            [self, run](const MarketFetchResult& r) {
        if (!self || run->gen != self->m_generation) return;
        if (!r.ok) {
            qWarning("[market] topic search failed (%s)%s", qPrintable(r.error),
                     r.rate_limited ? " [rate limited]" : "");
            self->topic_from_cache_or_keep(run, r.error, r.rate_limited);
            return;
        }
        QString err;
        run->repos = market_discovery::parse_search(r.body, &err);
        if (!err.isEmpty()) {
            self->topic_from_cache_or_keep(run, err, false);
            return;
        }
        self->fetch_repos(run);
    });
}

void MarketLoader::topic_from_cache_or_keep(const std::shared_ptr<Run>& run,
                                            const QString& reason,
                                            bool rate_limited) {
    run->result.topic_error = reason;
    run->result.topic_rate_limited = rate_limited;
    const QJsonObject c = read_cache_object(run->cache_dir, kTopicCacheFile);
    if (!c.isEmpty() && c.value(QStringLiteral("topic")).toString() == run->topic) {
        // 带标记的聚合目录缓存:只用标记的原始字节并复核(字节与标记
        // SHA-256 不一致即拒用该缓存),条目由字节重新解析,不采信缓存
        // 里的条目表;与本轮清单对照通过,或下载时已锚定且本轮清单不
        // 矛盾,才可显示已锚定。无标记旧缓存/实时搜索缓存照常可用,
        // 一律按未锚定明示。
        const bool marked = c.contains(QStringLiteral("catalog_anchor"));
        const bool via_catalog =
            c.value(QStringLiteral("via")).toString() == QStringLiteral("catalog");
        bool cache_usable = true;
        bool anchored = false;
        QString cache_reason;
        QList<MarketPlugin> unofficial;
        int repos = 0;
        if (marked && via_catalog) {
            const QByteArray body = QByteArray::fromBase64(
                c.value(QStringLiteral("catalog_bytes_b64")).toString().toLatin1());
            const QString sha = market_discovery::sha256_hex(body);
            const QString cached_url =
                c.value(QStringLiteral("catalog_url")).toString();
            QList<MarketTopicRepo> cat_repos;
            QList<QByteArray> cat_feeds;
            QString perr;
            // 缓存可久于目录新鲜期:以目录自身 generated 为解析时刻,
            // 只复核格式与逐条规则,不因缓存年龄拒用
            const qint64 generated = QDateTime::fromString(
                QJsonDocument::fromJson(body).object()
                    .value(QStringLiteral("generated")).toString(),
                Qt::ISODate).toSecsSinceEpoch();
            if (body.isEmpty() ||
                sha != c.value(QStringLiteral("catalog_sha256")).toString() ||
                !market_discovery::parse_catalog(body, run->topic, generated,
                                                 &cat_repos, &cat_feeds, &perr)) {
                cache_usable = false;
                set_community_unanchored(
                    run->result,
                    trl::L("社区插件缓存校验标记不一致，已拒绝该缓存，未锚定校验"));
                qWarning("[market] anchor: topic cache mark mismatch, cache rejected");
            } else {
                for (int i = 0; i < cat_repos.size(); ++i)
                    unofficial += market_discovery::parse_unofficial(
                        cat_feeds[i], cat_repos[i],
                        market_discovery::raw_market_url(cat_repos[i]),
                        &run->dropped);
                repos = cat_repos.size();
                const bool official_cat =
                    market_discovery::is_official_catalog_url(cached_url);
                const bool published = manifest_published_for(
                    run->anchor_fetched, run->anchor.community_sha256,
                    run->anchor.community_url,
                    market_discovery::default_catalog_url());
                const bool manifest_ok =
                    published && sha_matches(sha, run->anchor.community_sha256,
                                             run->anchor.community_prev_sha256);
                const bool manifest_bad = published && !manifest_ok;
                anchored = official_cat &&
                           (manifest_ok ||
                            (c.value(QStringLiteral("catalog_anchor")).toString() ==
                                 QStringLiteral("verified") &&
                             !manifest_bad));
                run->result.catalog_url = cached_url;
                run->result.catalog_custom = !official_cat;
                cache_reason = !official_cat
                    ? trl::L("社区插件来自自定义聚合目录缓存，未经官方校验锚定")
                    : manifest_bad
                          ? trl::L("社区插件缓存与当前官方校验清单不一致，未锚定校验")
                          : trl::L("社区插件来自缓存，未锚定校验");
            }
        } else {
            for (const QJsonValue& ev : c.value(QStringLiteral("repos")).toArray()) {
                const QJsonObject e = ev.toObject();
                MarketTopicRepo repo;
                repo.owner = e.value(QStringLiteral("owner")).toString();
                repo.name = e.value(QStringLiteral("name")).toString();
                repo.default_branch = e.value(QStringLiteral("default_branch")).toString();
                // 缓存同样不可信(本地可被改写):按远端同一规则复核
                if (!valid_owner(repo.owner) || !valid_repo_name(repo.name) ||
                    !valid_branch(repo.default_branch))
                    continue;
                repo.full_name = repo.owner + QLatin1Char('/') + repo.name;
                repo.html_url = QStringLiteral("https://github.com/") + repo.full_name;
                const QByteArray feed =
                    QJsonDocument(e.value(QStringLiteral("feed")).toObject()).toJson();
                unofficial += market_discovery::parse_unofficial(
                    feed, repo, market_discovery::raw_market_url(repo), &run->dropped);
                ++repos;
            }
            cache_reason = marked
                ? trl::L("社区插件来自缓存，未锚定校验")
                : trl::L("社区插件来自旧缓存（无校验标记），未锚定校验");
        }
        if (cache_usable) {
            run->unofficial = unofficial;
            run->result.topic_repo_count = repos;
            run->result.topic_tier = MarketTier::Cache;
            run->result.topic_source = MarketTopicSource::Cache;
            run->result.topic_cache_anchored = anchored;
            run->result.catalog_anchor = anchored
                ? MarketAnchorState::Verified
                : MarketAnchorState::Unanchored;
            if (anchored)
                run->result.community_anchor_error.clear();
            else
                set_community_unanchored(run->result, cache_reason);
            finish(run);
            return;
        }
    }
    if (!m_last_topic.isEmpty()) {
        // 无磁盘缓存(如缓存目录不可写):保留本会话上次结果,不清空列表;
        // 本轮未复核锚定,状态行明示未在本轮锚定校验
        run->unofficial = m_last_topic;
        run->result.topic_tier = MarketTier::Cache;
        run->result.topic_source = MarketTopicSource::Session;
        run->result.catalog_anchor = MarketAnchorState::Unanchored;
        run->result.catalog_custom = false;
        run->result.topic_cache_anchored = false;
        set_community_unanchored(
            run->result, trl::L("社区插件为本会话上次结果，未在本轮锚定校验"));
    } else {
        run->result.topic_tier = MarketTier::None;
        run->result.catalog_anchor = MarketAnchorState::Unanchored;
        run->result.catalog_custom = false;
        run->result.topic_cache_anchored = false;
    }
    finish(run);
}

void MarketLoader::fetch_repos(const std::shared_ptr<Run>& run) {
    run->per_repo.resize(run->repos.size());
    run->cache_entries.resize(run->repos.size());
    if (run->repos.isEmpty()) {
        finish_topic_remote(run);
        return;
    }
    pump_repos(run);
}

void MarketLoader::pump_repos(const std::shared_ptr<Run>& run) {
    while (run->in_flight < market_discovery::kTopicMaxConcurrent &&
           run->next < run->repos.size()) {
        const int idx = run->next++;
        ++run->in_flight;
        m_max_in_flight = qMax(m_max_in_flight, run->in_flight);
        const MarketTopicRepo repo = run->repos[idx];
        const QString raw = market_discovery::raw_market_url(repo);
        // 社区来源不走镜像:只请求官方 raw 地址(镜像可同改 feed 与 sha256)
        QPointer<MarketLoader> self(this);
        fetcher(raw, [self, run, idx, repo, raw](const MarketFetchResult& r) {
            if (!self || run->gen != self->m_generation) return;
            --run->in_flight;
            ++run->done;
            if (r.ok) {
                run->per_repo[idx] = market_discovery::parse_unofficial(
                    r.body, repo, raw, &run->dropped);
                if (looks_like_feed(r.body)) {
                    run->cache_entries[idx] = QJsonObject{
                        {QStringLiteral("owner"), repo.owner},
                        {QStringLiteral("name"), repo.name},
                        {QStringLiteral("default_branch"), repo.default_branch},
                        {QStringLiteral("stars"), repo.stars},
                        {QStringLiteral("feed"), QJsonDocument::fromJson(r.body).object()}};
                }
            } else {
                qInfo("[market] topic: %s has no usable market.json (%s)",
                      qPrintable(repo.full_name), qPrintable(r.error));
            }
            if (run->done >= run->repos.size())
                self->finish_topic_remote(run);
            else
                self->pump_repos(run);
        });
    }
}

void MarketLoader::finish_topic_remote(const std::shared_ptr<Run>& run) {
    QJsonArray entries;
    int repos = 0;
    for (int i = 0; i < run->repos.size(); ++i) {
        run->unofficial += run->per_repo[i];
        if (!run->cache_entries[i].isEmpty()) {
            entries.append(run->cache_entries[i]);
            ++repos;
        }
    }
    run->result.topic_repo_count = repos;
    run->result.topic_tier = MarketTier::Remote;
    run->result.topic_source = MarketTopicSource::Live;
    run->result.catalog_anchor = MarketAnchorState::Unanchored;
    run->result.catalog_custom = false;
    run->result.topic_cache_anchored = false;
    set_community_unanchored(run->result,
                             trl::L("社区插件来自实时搜索，未经官方校验锚定"));
    m_last_topic = run->unofficial;
    write_topic_cache(run, entries, QStringLiteral("search"));
    finish(run);
}

void MarketLoader::write_topic_cache(const std::shared_ptr<Run>& run,
                                     const QJsonArray& entries, const QString& via) {
    // 聚合目录缓存另存原始字节、其 SHA-256、目录地址与下载时锚定状态,
    // 回落用缓存时复核标记;实时搜索缓存无目录字节,标记为未锚定
    const bool via_catalog = via == QStringLiteral("catalog");
    const QJsonObject wrap{
        {QStringLiteral("format"), kCacheFormat},
        {QStringLiteral("fetched_at"), double(QDateTime::currentSecsSinceEpoch())},
        {QStringLiteral("topic"), run->topic},
        {QStringLiteral("via"), via},
        {QStringLiteral("catalog_url"),
         via_catalog ? run->catalog_hit_url : QString()},
        {QStringLiteral("catalog_anchor"),
         via_catalog && run->result.catalog_anchor == MarketAnchorState::Verified
             ? QStringLiteral("verified")
             : QStringLiteral("unanchored")},
        {QStringLiteral("catalog_sha256"),
         via_catalog ? market_discovery::sha256_hex(run->catalog_body) : QString()},
        {QStringLiteral("catalog_bytes_b64"),
         via_catalog ? QString::fromLatin1(run->catalog_body.toBase64())
                     : QString()},
        {QStringLiteral("repos"), entries}};
    QString werr;
    if (!market_discovery::write_cache(run->cache_dir,
                                       QString::fromLatin1(kTopicCacheFile),
                                       QJsonDocument(wrap).toJson(QJsonDocument::Compact),
                                       &werr))
        qWarning("[market] topic cache write failed: %s", qPrintable(werr));
}

void MarketLoader::finish(const std::shared_ptr<Run>& run) {
    if (run->gen != m_generation) return;
    if (run->result.topic_tier == MarketTier::Cache && run->result.topic_error.isEmpty())
        m_last_topic = run->unofficial;
    run->result.plugins =
        market_discovery::merge(run->official, run->unofficial, &run->dropped);
    run->result.dropped = run->dropped;
    // 未锚定原因汇总只含实际展示来源的原因(社区关闭/无条目不计入)
    QStringList unanchored;
    if (run->result.official_anchor != MarketAnchorState::Verified &&
        !run->result.official_anchor_error.isEmpty())
        unanchored << run->result.official_anchor_error;
    if ((run->result.topic_source != MarketTopicSource::None ||
         run->result.catalog_anchor == MarketAnchorState::Mismatch) &&
        run->result.catalog_anchor != MarketAnchorState::Verified &&
        !run->result.community_anchor_error.isEmpty())
        unanchored << run->result.community_anchor_error;
    run->result.anchor_error = unanchored.join(QStringLiteral("；"));
    qInfo("[market] loaded: official=%d (tier %d, anchor %d), community=%d from %d repos (tier %d, source %d, catalog anchor %d)%s",
          int(run->official.size()), int(run->result.official_tier),
          int(run->result.official_anchor),
          int(run->result.plugins.size() - run->official.size()),
          run->result.topic_repo_count, int(run->result.topic_tier),
          int(run->result.topic_source), int(run->result.catalog_anchor),
          run->result.anchor_error.isEmpty()
              ? ""
              : qPrintable(QStringLiteral(" unanchored: ") + run->result.anchor_error));
    emit loaded(run->result);
}
