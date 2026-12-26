/// @file market_discovery_probe.cpp
/// @brief 插件市场社区发现(聚合目录 → 实时 topic 搜索 → 缓存)+ 三级回落回归探针(src/plugin/market/market_discovery.*)
/// @details 不联网:MarketLoader 的 fetcher / official_fetcher 注入为本地假实现(QTimer 异步回调),
///          仅最后一组用默认 fetcher 读 file:// feed(BPLC_ALLOW_FILE_FEED=1,不经镜像解析)。
///          覆盖:GitHub 搜索 JSON 解析(上限/归档/fork/官方仓/非法 owner·name·branch/去重/
///          stars 排序/错误体)、限流判定、社区条目标记(未审核/作者=owner/sha256 与 https
///          过滤/来源地址)、身份即来源(feed_entry_for/update_for 只认同来源)、
///          社区条目最小版本(min_api/min_wire/min_app 保留并在下载前拒装)、官方同名优先、
///          缓存原子写读、回落顺序(远端 → 缓存 → 内置)、topic TTL / 强制刷新 / 限流保留结果、
///          topic 关闭、社区来源不走镜像(官方 feed/聚合目录才走)、同名社区并列(entry_key)与
///          替换判定(replace_target)、聚合目录解析校验(版本/topic/48 h/逐条复核/stars 排序)与
///          来源顺序(聚合目录 → 实时搜索 → 缓存,BPLC_MARKET_CATALOG 前插/off)、并发上限、重入作废、
///          官方校验锚定(清单解析/锚定通过/篡改硬失败/服务器不可达与未发布回落明示)、
///          状态行官方/社区分别标明(feed 已发布+community 未发布走实时搜索、自定义目录不误报
///          不可达)与缓存锚定标记(原始字节+SHA-256+状态落盘、回落复核、旧缓存无标记按未锚定)。
///          预期输出 `RESULT: ALL PASS (N checks)`,exit 0。
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <cstdio>

#include "market_discovery.h"
#include "plugin_market.h"
#include "plugin_versions.h"

namespace {
int g_checks = 0;
int g_fails = 0;

void check(bool cond, const char* msg) {
    ++g_checks;
    if (cond) {
        std::printf("ok: %s\n", msg);
    } else {
        ++g_fails;
        std::printf("FAIL: %s\n", msg);
    }
    std::fflush(stdout);
}

const QString kSha(64, QLatin1Char('a'));
const QString kOfficialUrl =
    QStringLiteral("https://raw.githubusercontent.com/aron566/BPLC_Plugin_Market/main/market.json");
const QString kRaw = QStringLiteral("https://raw.githubusercontent.com/");

QJsonObject version_obj(const QString& ver, const QString& sha = kSha,
                        const QString& url = QString(), const QString& abi = QString()) {
    QJsonObject v{{"version", ver},
                  {"url", url.isEmpty() ? "https://example.invalid/pkg-" + ver + ".zip" : url},
                  {"sha256", sha},
                  {"size", 10}};
    if (!abi.isEmpty()) {
        v["abi"] = abi;
        v["platforms"] = QJsonArray{PluginMarket::current_platform()};
    }
    return v;
}

QJsonObject plugin_obj(const QString& name, const QJsonArray& versions,
                       const QString& author = QString(),
                       const QString& readme = QString()) {
    QJsonObject o{{"name", name}, {"display_name", name}, {"versions", versions}};
    if (!author.isEmpty()) o["author"] = author;
    if (!readme.isEmpty()) o["readme_url"] = readme;
    return o;
}

QByteArray feed_bytes(const QJsonArray& plugins) {
    return QJsonDocument(QJsonObject{{"version", 1}, {"plugins", plugins}}).toJson();
}

QJsonObject repo_item(const QString& owner, const QString& name,
                      const QString& branch = QStringLiteral("main"),
                      bool archived = false, int stars = 0, bool fork = false) {
    return QJsonObject{{"name", name},
                       {"full_name", owner + "/" + name},
                       {"owner", QJsonObject{{"login", owner}}},
                       {"default_branch", branch},
                       {"html_url", "https://evil.example/" + name},
                       {"archived", archived},
                       {"stargazers_count", stars},
                       {"fork", fork}};
}

QByteArray search_bytes(const QJsonArray& items) {
    return QJsonDocument(QJsonObject{{"total_count", items.size()},
                                     {"incomplete_results", false},
                                     {"items", items}})
        .toJson();
}

/// 聚合目录中的一个仓库条目(source 缺省由 repo 推出)
QJsonObject cat_item(const QString& owner, const QString& name, int stars,
                     const QJsonArray& entries, const QString& branch = QStringLiteral("main"),
                     const QString& source = QString(), const QString& owner_field = QString()) {
    return QJsonObject{{"repo", owner + "/" + name},
                       {"owner", owner_field.isEmpty() ? owner : owner_field},
                       {"default_branch", branch},
                       {"stars", stars},
                       {"pushed", "2026-12-20T00:00:00Z"},
                       {"source", source.isEmpty()
                                      ? "https://raw.githubusercontent.com/" + owner + "/" + name +
                                            "/" + branch + "/market.json"
                                      : source},
                       {"entries", entries}};
}

QByteArray catalog_bytes(const QJsonArray& items, qint64 age_secs = 60, int version = 1,
                         const QString& topic = QStringLiteral("bplc-plugin")) {
    const QString gen = QDateTime::currentDateTimeUtc().addSecs(-age_secs).toString(Qt::ISODate);
    return QJsonDocument(QJsonObject{{"version", version},
                                     {"generated", gen},
                                     {"topic", topic},
                                     {"plugins", items}})
        .toJson();
}

/// 假网络:url → 结果;异步回调(QTimer 0 ms),记录调用与在途峰值
struct FakeNet {
    QMap<QString, MarketFetchResult> routes;
    QStringList calls;
    int search_calls = 0;
    int in_flight = 0;
    int peak = 0;
    int delay_ms = 0;

    MarketFetchFn fn() {
        return [this](const QString& url, std::function<void(const MarketFetchResult&)> done) {
            calls << url;
            if (url.startsWith(QStringLiteral("https://api.github.com/"))) ++search_calls;
            ++in_flight;
            peak = qMax(peak, in_flight);
            MarketFetchResult r;
            if (routes.contains(url)) {
                r = routes.value(url);
            } else {
                r.http_status = 404;
                r.error = QStringLiteral("404 Not Found");
            }
            QTimer::singleShot(delay_ms, [this, r, done]() {
                --in_flight;
                done(r);
            });
        };
    }
};

MarketFetchResult ok_body(const QByteArray& body, const QString& mirror = QString()) {
    MarketFetchResult r;
    r.ok = true;
    r.http_status = 200;
    r.body = body;
    r.mirror_prefix = mirror;
    return r;
}

MarketFetchResult fail(const QString& why, int status = 0, bool rate = false) {
    MarketFetchResult r;
    r.error = why;
    r.http_status = status;
    r.rate_limited = rate;
    return r;
}

/// 跑一次 load,等 loaded(最多 5 s)
bool run_load(MarketLoader& l, bool force, MarketLoadResult* out, int* emitted = nullptr) {
    QEventLoop loop;
    int n = 0;
    auto c = QObject::connect(&l, &MarketLoader::loaded, [&](const MarketLoadResult& r) {
        ++n;
        *out = r;
        loop.quit();
    });
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    l.load(kOfficialUrl, force);
    if (n == 0) loop.exec();
    QObject::disconnect(c);
    if (emitted) *emitted = n;
    return n > 0;
}

const MarketPlugin* find(const QList<MarketPlugin>& l, const QString& name) {
    for (const MarketPlugin& p : l)
        if (p.name == name) return &p;
    return nullptr;
}

QString repo_raw(const QString& owner, const QString& name) {
    return kRaw + owner + "/" + name + "/main/market.json";
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("BPLC_MarketDiscoveryProbe"));
    QCoreApplication::setApplicationVersion(QStringLiteral("1.3.0"));
    QTemporaryDir tmp;
    check(tmp.isValid(), "temp dir");
    // 默认缓存目录也指到临时目录,绝不写用户数据目录
    qputenv("BPLC_MARKET_CACHE_DIR", QFile::encodeName(tmp.filePath("default-cache")));
    qunsetenv("BPLC_MARKET_CATALOG");   // 聚合目录用默认官方地址(各用例注入假网络)

    // ---------------- 1. topic 配置 ----------------
    qputenv("BPLC_MARKET_TOPIC", "");
    check(market_discovery::default_topic().isEmpty(), "BPLC_MARKET_TOPIC empty disables discovery");
    qputenv("BPLC_MARKET_TOPIC", "my-topic");
    check(market_discovery::default_topic() == "my-topic", "BPLC_MARKET_TOPIC overrides topic");
    check(market_discovery::is_valid_topic("bplc-plugin") &&
              !market_discovery::is_valid_topic("Bad Topic") &&
              !market_discovery::is_valid_topic("x&q=stars:>1") &&
              !market_discovery::is_valid_topic(""),
          "topic validation");
    check(market_discovery::search_url("bplc-plugin") ==
              "https://api.github.com/search/repositories?q=topic:bplc-plugin&sort=stars&order=desc&per_page=100",
          "search URL");
    check(market_discovery::cache_dir() == tmp.filePath("default-cache"),
          "BPLC_MARKET_CACHE_DIR overrides cache dir");

    // ---------------- 2. GitHub 搜索 JSON 解析 ----------------
    {
        QJsonArray items{repo_item("alice", "bplc-a"),
                         repo_item("bob", "bplc-b", "dev/v2"),
                         repo_item("carol", "old", "main", true),       // 归档:跳过
                         repo_item("../x", "evil"),                     // 非法 owner
                         repo_item("dave", ".."),                       // 非法 name
                         repo_item("erin", "r", "a/../b"),              // 非法 branch
                         repo_item("frank", "r", "-x y"),               // 非法 branch
                         repo_item("Alice", "BPLC-A")};                 // 大小写重复:去重
        QString err;
        const QList<MarketTopicRepo> repos = market_discovery::parse_search(search_bytes(items), &err);
        check(err.isEmpty() && repos.size() == 2, "search: 2 valid repos kept (archived/unsafe/dup skipped)");
        check(repos.size() == 2 && repos[0].full_name == "alice/bplc-a" &&
                  repos[1].default_branch == "dev/v2",
              "search: order and default_branch kept");
        check(repos.size() == 2 && repos[0].html_url == "https://github.com/alice/bplc-a",
              "search: html_url rebuilt from owner/name (response html_url ignored)");
        check(repos.size() == 2 &&
                  market_discovery::raw_market_url(repos[1]) ==
                      "https://raw.githubusercontent.com/bob/bplc-b/dev/v2/market.json",
              "raw market.json URL");
        QJsonArray many;
        for (int i = 0; i < 80; ++i) many.append(repo_item("u" + QString::number(i), "r"));
        check(market_discovery::parse_search(search_bytes(many), &err).size() ==
                  market_discovery::kTopicMaxRepos,
              "search: capped at kTopicMaxRepos (50)");
        // fork / 官方仓不陈列;按 stars 降序,同星数保持响应顺序
        const QJsonArray ranked{repo_item("low", "r", "main", false, 1),
                                repo_item("forker", "copy", "main", false, 99, true),
                                repo_item("aron566", "BPLC_Plugin_Market", "main", false, 50),
                                repo_item("ARON566", "hplc_wireshark", "main", false, 40),
                                repo_item("high", "r", "main", false, 30),
                                repo_item("tie1", "r", "main", false, 5),
                                repo_item("tie2", "r", "main", false, 5)};
        const QList<MarketTopicRepo> rk = market_discovery::parse_search(search_bytes(ranked), &err);
        check(rk.size() == 4, "search: fork and official repositories skipped");
        check(rk.size() == 4 && rk[0].owner == "high" && rk[1].owner == "tie1" &&
                  rk[2].owner == "tie2" && rk[3].owner == "low" && rk[0].stars == 30,
              "search: sorted by stars desc, ties keep response order");
        QJsonArray many2;
        for (int i = 0; i < 60; ++i) many2.append(repo_item("v" + QString::number(i), "r", "main", false, i));
        const QList<MarketTopicRepo> top = market_discovery::parse_search(search_bytes(many2), &err);
        check(top.size() == market_discovery::kTopicMaxRepos && top[0].owner == "v59" &&
                  top.last().owner == "v10",
              "search: cap keeps the most-starred repositories");
        err.clear();
        market_discovery::parse_search(R"({"message":"API rate limit exceeded"})", &err);
        check(err.contains("API rate limit exceeded"), "search: error body reported");
        err.clear();
        market_discovery::parse_search("not json", &err);
        check(!err.isEmpty(), "search: invalid JSON reported");
    }

    // ---------------- 3. 限流判定 ----------------
    check(market_discovery::is_rate_limited(429, "", ""), "rate limit: 429");
    check(market_discovery::is_rate_limited(403, "0", ""), "rate limit: 403 + remaining 0");
    check(market_discovery::is_rate_limited(403, "", "{\"message\":\"API rate limit exceeded for 1.2.3.4\"}"),
          "rate limit: 403 + rate limit body");
    check(!market_discovery::is_rate_limited(403, "42", "{\"message\":\"Forbidden\"}"),
          "rate limit: plain 403 is not rate limit");
    check(!market_discovery::is_rate_limited(404, "0", ""), "rate limit: 404 is not rate limit");

    // ---------------- 4. 社区条目标记 ----------------
    {
        MarketTopicRepo repo;
        repo.owner = "alice";
        repo.name = "bplc-a";
        repo.full_name = "alice/bplc-a";
        repo.default_branch = "main";
        repo.html_url = "https://github.com/alice/bplc-a";
        const QString raw = market_discovery::raw_market_url(repo);
        const QJsonArray plugins{
            plugin_obj("comm-a", QJsonArray{version_obj("1.0.0", ""), version_obj("1.1.0")}, "",
                       "file:///etc/passwd"),
            plugin_obj("comm-nosha", QJsonArray{version_obj("1.0.0", "xyz")}),
            plugin_obj("comm-file", QJsonArray{version_obj("1.0.0", kSha, "file:///tmp/p.zip")}),
            plugin_obj("../evil", QJsonArray{version_obj("1.0.0")}),
            plugin_obj("comm-b", QJsonArray{version_obj("2.0.0")}, "Bob",
                       "https://raw.githubusercontent.com/alice/bplc-a/main/README.md"),
            plugin_obj("comm-http", QJsonArray{version_obj("1.0.0", kSha, "http://example.invalid/p.zip")}),
            plugin_obj("comm-c", QJsonArray{version_obj("1.0.0", kSha, "http://example.invalid/old.zip"),
                                            version_obj("1.1.0")},
                       "", "http://example.invalid/README.md")};
        QStringList dropped;
        const QList<MarketPlugin> got = market_discovery::parse_unofficial(
            feed_bytes(plugins), repo, raw, &dropped);
        check(got.size() == 3, "unofficial: 3 of 7 entries kept");
        const MarketPlugin* a = find(got, "comm-a");
        check(a && a->origin == MarketOrigin::Unofficial, "unofficial: tagged Unofficial");
        check(a && a->author == "alice", "unofficial: author is repo owner");
        check(a && a->versions.size() == 1 && a->versions[0].version == "1.1.0",
              "unofficial: version without sha256 dropped");
        check(a && a->source == raw && a->repo_url == repo.html_url,
              "unofficial: source = raw URL, repo_url = repo page");
        check(a && a->mirror_prefix.isEmpty(),
              "unofficial: community entries never carry a mirror prefix (no mirror for community sources)");
        check(a && a->readme_url.isEmpty(), "unofficial: non-http readme_url cleared");
        const MarketPlugin* b = find(got, "comm-b");
        check(b && b->author == "alice" && !b->readme_url.isEmpty(),
              "unofficial: self-declared author ignored (owner shown), https readme kept");
        const MarketPlugin* c = find(got, "comm-c");
        check(c && c->versions.size() == 1 && c->versions[0].version == "1.1.0" &&
                  c->readme_url.isEmpty(),
              "unofficial: http package version and http readme dropped (https only)");
        check(dropped.size() == 4 && dropped.join("|").contains("comm-nosha@alice/bplc-a") &&
                  dropped.join("|").contains("comm-file@") && dropped.join("|").contains("comm-http@") &&
                  dropped.join("|").contains("unsafe name"),
              "unofficial: no-sha / file:// / http-only / unsafe-name entries reported as dropped");
        dropped.clear();
        check(market_discovery::parse_unofficial("{oops", repo, raw, &dropped).isEmpty() &&
                  dropped.size() == 1,
              "unofficial: invalid market.json dropped");
        dropped.clear();
        check(market_discovery::parse_unofficial(R"({"items":[]})", repo, raw, &dropped).isEmpty() &&
                  dropped.size() == 1,
              "unofficial: JSON without plugins array dropped");
        // 社区 feed 自称 origin/official 无效:来源只由加载器决定
        const QByteArray spoof = QJsonDocument(QJsonObject{
            {"plugins", QJsonArray{QJsonObject{{"name", "comm-s"}, {"origin", "official"},
                                               {"versions", QJsonArray{version_obj("1.0.0")}}}}}}).toJson();
        const QList<MarketPlugin> sp =
            market_discovery::parse_unofficial(spoof, repo, raw, nullptr);
        check(sp.size() == 1 && sp[0].origin == MarketOrigin::Unofficial,
              "unofficial: feed cannot claim official origin");
    }

    // ---------------- 4b. 社区条目最小版本(min_api/min_wire/min_app)----------------
    // 社区 market.json 经 parse_feed 读入,最小版本字段原样保留、条目照常列出;
    // 安装走与官方同一 install_market_plugin 预检:宿主不足在下载前同步拒装,
    // 文案含双方版本(包内 plugin.json 复检由 manifest-version-probe 覆盖)。
    {
        MarketTopicRepo repo;
        repo.owner = "carol";
        repo.name = "bplc-min";
        repo.full_name = "carol/bplc-min";
        repo.default_branch = "main";
        repo.html_url = "https://github.com/carol/bplc-min";
        QJsonObject vw = version_obj("1.0.0");
        vw["min_wire_version"] = kPluginHostWireVersion + 1;
        QJsonObject va = version_obj("1.0.0");
        va["min_api_version"] = kPluginHostApiVersion + 1;
        QJsonObject vp = version_obj("1.0.0");
        vp["min_app_version"] = "9.9.9";
        const QJsonArray plugins{plugin_obj("comm-wire", QJsonArray{vw}),
                                 plugin_obj("comm-api", QJsonArray{va}),
                                 plugin_obj("comm-app", QJsonArray{vp})};
        const QList<MarketPlugin> got = market_discovery::parse_unofficial(
            feed_bytes(plugins), repo, market_discovery::raw_market_url(repo), nullptr);
        const MarketPlugin* w = find(got, "comm-wire");
        const MarketPlugin* a = find(got, "comm-api");
        const MarketPlugin* p = find(got, "comm-app");
        check(got.size() == 3 && w && a && p &&
                  w->versions[0].min_wire_version == kPluginHostWireVersion + 1 &&
                  a->versions[0].min_api_version == kPluginHostApiVersion + 1 &&
                  p->versions[0].min_app_version == "9.9.9",
              "unofficial min-version: min_wire/min_api/min_app kept, entries still listed");
        auto refused = [](const MarketPlugin* mp, const QString& needle1, const QString& needle2) {
            PluginMarket mk;
            bool done = false, ok = true;
            QString err;
            QObject::connect(&mk, &PluginMarket::install_finished,
                             [&](bool r, const QString& e, const QString&) {
                                 done = true; ok = r; err = e;
                             });
            mk.install_market_plugin(*mp, 0);
            // 同步 emit = 下载前拒绝(未发起网络请求)
            return done && !ok && err.contains(needle1) && err.contains(needle2);
        };
        check(w && refused(w, QStringLiteral("host wire >= %1").arg(kPluginHostWireVersion + 1),
                           QStringLiteral("host wire %1").arg(kPluginHostWireVersion)),
              "unofficial min-version: min_wire too new refused before download, both versions");
        check(a && refused(a, QStringLiteral("host api >= %1").arg(kPluginHostApiVersion + 1),
                           QStringLiteral("host api %1").arg(kPluginHostApiVersion)),
              "unofficial min-version: min_api too new refused before download, both versions");
        check(p && refused(p, QStringLiteral("9.9.9"), QStringLiteral("1.3.0")),
              "unofficial min-version: min_app too new refused before download, both versions");
    }

    // ---------------- 5. 合并:官方同名优先,社区同名并列 ----------------
    {
        QString err;
        QList<MarketPlugin> official = PluginMarket::parse_feed(
            feed_bytes(QJsonArray{plugin_obj("js-topo", QJsonArray{version_obj("1.0.0")})}), &err,
            kOfficialUrl);
        MarketPlugin u1;
        u1.name = "js-topo";
        u1.origin = MarketOrigin::Unofficial;
        u1.repo_url = "https://github.com/mallory/fake";
        MarketPlugin u2 = u1;
        u2.name = "comm-a";
        u2.repo_url = "https://github.com/alice/a";
        MarketPlugin u3 = u2;
        u3.repo_url = "https://github.com/bob/b";
        MarketPlugin u4 = u2;   // 同一仓库内重名
        QStringList dropped;
        const QList<MarketPlugin> merged =
            market_discovery::merge(official, QList<MarketPlugin>{u1, u2, u3, u4}, &dropped);
        check(merged.size() == 3, "merge: official + 2 same-named community entries side by side");
        const MarketPlugin* t = find(merged, "js-topo");
        check(t && t->origin == MarketOrigin::Official, "merge: official wins name collision (community hidden)");
        check(merged.size() == 3 && merged[1].repo_url == "https://github.com/alice/a" &&
                  merged[2].repo_url == "https://github.com/bob/b",
              "merge: same-named community entries keep source order (stars)");
        check(dropped.size() == 2 && dropped[0].contains("shadowed by official") &&
                  dropped[0].contains("mallory/fake") && dropped[1].contains("same repo"),
              "merge: shadowed and same-repo duplicates logged");
        // 列表键:与插件名不同,按来源仓库区分
        check(market_discovery::entry_key(official[0]) == "official#js-topo" &&
                  market_discovery::entry_key(u2) == "alice/a#comm-a" &&
                  market_discovery::entry_key(u3) == "bob/b#comm-a",
              "entry_key: official#name / owner/repo#name");
        MarketPlugin up = u2;
        up.repo_url = "https://github.com/Alice/A";
        check(market_discovery::entry_key(up) == market_discovery::entry_key(u2) &&
                  market_discovery::entry_key(u2) != market_discovery::entry_key(u3) &&
                  market_discovery::entry_key(u2) != u2.name,
              "entry_key: case-insensitive repo, distinct per repo, distinct from plugin name");
    }

    // ---------------- 5b. 身份即来源:更新只认同来源 ----------------
    {
        auto mk = [](const QString& name, const QString& ver, const QString& repo) {
            MarketPlugin p;
            p.name = name;
            p.versions.append(MarketVersion{});
            p.versions[0].version = ver;
            p.versions[0].sha256 = kSha;
            p.versions[0].url = "https://example.invalid/" + name + ".zip";
            if (!repo.isEmpty()) {
                p.origin = MarketOrigin::Unofficial;
                p.repo_url = "https://github.com/" + repo;
            }
            return p;
        };
        auto inst = [](const QString& name, const QString& ver, const QString& repo) {
            InstalledPlugin ip;
            ip.manifest.name = name;
            ip.manifest.version = ver;
            ip.origin_repo = repo;
            return ip;
        };
        // 社区装自 alice/a;抢注者 mallory/a 发同名更高版本
        const QList<MarketPlugin> feed{mk("comm-x", "9.0.0", "mallory/a"),
                                       mk("comm-x", "1.1.0", "alice/a"),
                                       mk("off-y", "2.0.0", ""),
                                       mk("comm-z", "5.0.0", "mallory/z")};
        const InstalledPlugin from_alice = inst("comm-x", "1.0.0", "Alice/A");
        const MarketVersion* u = PluginMarket::update_for(from_alice, feed);
        check(u && u->version == "1.1.0",
              "identity: community install updates only from its own repo (case-insensitive), not the squatter");
        const MarketPlugin* fe = PluginMarket::feed_entry_for(from_alice, feed);
        check(fe && fe->repo_url == "https://github.com/alice/a", "identity: feed_entry_for picks same-source entry");
        check(PluginMarket::update_for(inst("comm-x", "1.0.0", "bob/a"), feed) == nullptr,
              "identity: community install from a repo no longer listed gets no update");
        check(PluginMarket::update_for(inst("off-y", "1.0.0", ""), feed) != nullptr,
              "identity: official/offline install still updates from official feed");
        check(PluginMarket::update_for(inst("off-y", "1.0.0", "alice/y"), feed) == nullptr,
              "identity: community install not updated by same-named official entry");
        check(PluginMarket::update_for(inst("comm-z", "1.0.0", ""), feed) == nullptr,
              "identity: official/offline install never updated from a community repo");
        check(PluginMarket::origin_repo_of(feed[1]) == "alice/a" &&
                  PluginMarket::origin_repo_of(feed[2]).isEmpty(),
              "identity: origin_repo_of = owner/repo for community, empty for official");
        // 替换判定(安装目录按插件名):同名不同源 = 替换;同名同源 = 更新
        const QList<InstalledPlugin> installed{from_alice, inst("off-y", "1.0.0", "")};
        const InstalledPlugin* rt = PluginMarket::replace_target(feed[0], installed);
        check(rt && rt->origin_repo == "Alice/A",
              "replace: same-named entry from another repo replaces the installed community plugin");
        check(PluginMarket::replace_target(feed[1], installed) == nullptr,
              "replace: same name + same repo (case-insensitive) is a normal update, no replace");
        check(PluginMarket::replace_target(mk("comm-x", "1.0.0", ""), installed) == &installed[0],
              "replace: official entry replaces an installed community plugin of the same name");
        check(PluginMarket::replace_target(mk("off-y", "3.0.0", "bob/y"), installed) == &installed[1],
              "replace: community entry replaces an installed official plugin of the same name");
        check(PluginMarket::replace_target(feed[2], installed) == nullptr &&
                  PluginMarket::replace_target(feed[3], installed) == nullptr,
              "replace: official update and not-installed name need no replace confirmation");
        check(PluginMarket::same_source(from_alice, feed[1]) &&
                  !PluginMarket::same_source(from_alice, feed[0]) &&
                  PluginMarket::same_source(installed[1], feed[2]),
              "replace: same_source matches official<->official and community<->same repo only");
    }

    // ---------------- 6. 缓存写读 / 内置副本 ----------------
    {
        const QString d = tmp.filePath("cache-io/sub");
        QString err;
        check(market_discovery::write_cache(d, "x.json", "first", &err), "cache: write creates dir");
        check(market_discovery::write_cache(d, "x.json", "second", &err), "cache: overwrite");
        check(market_discovery::read_cache(d, "x.json") == "second", "cache: read back");
        check(QDir(d).entryList(QDir::Files | QDir::Hidden).size() == 1,
              "cache: no temp file left behind (temp + rename)");
        check(market_discovery::read_cache(d, "missing.json").isEmpty(), "cache: missing file empty");
        const QByteArray emb = market_discovery::embedded_feed();
        QString perr;
        const QList<MarketPlugin> ep = PluginMarket::parse_feed(emb, &perr);
        check(!emb.isEmpty() && perr.isEmpty() && find(ep, "js-topo") != nullptr,
              "embedded: official feed compiled in (qrc) and parses");
    }

    // ---------------- 7. MarketLoader:远端全通 ----------------
    const QString cache = tmp.filePath("loader-cache");
    const QString mirror = QStringLiteral("https://mirror.example/");
    const QByteArray official_feed = feed_bytes(QJsonArray{
        plugin_obj("js-topo", QJsonArray{version_obj("1.3.0")}, "bplc"),
        plugin_obj("lua-diag", QJsonArray{version_obj("1.0.0")}, "bplc")});
    const QJsonArray search_items{repo_item("r1", "p"), repo_item("r2", "p"), repo_item("r3", "p"),
                                  repo_item("r4", "p"), repo_item("r5", "p", "main", false, 10),
                                  repo_item("r6", "p")};
    FakeNet off;
    off.routes[kOfficialUrl] = ok_body(official_feed, mirror);
    FakeNet net;
    net.routes[market_discovery::search_url("bplc-plugin")] = ok_body(search_bytes(search_items));
    net.routes[repo_raw("r1", "p")] = ok_body(feed_bytes(QJsonArray{
        plugin_obj("comm-a", QJsonArray{version_obj("1.0.0")}),
        plugin_obj("js-topo", QJsonArray{version_obj("9.9.9")})}));   // 冒充官方:被丢
    net.routes[repo_raw("r2", "p")] = ok_body(feed_bytes(QJsonArray{
        plugin_obj("comm-b", QJsonArray{version_obj("1.0.0")})}));
    // r3: 404(无 market.json)
    net.routes[repo_raw("r4", "p")] = ok_body("garbage");
    net.routes[repo_raw("r5", "p")] = ok_body(feed_bytes(QJsonArray{
        plugin_obj("comm-a", QJsonArray{version_obj("2.0.0")})}));   // 与 r1 重名:并列,stars 多者在前
    net.routes[repo_raw("r6", "p")] = ok_body(feed_bytes(QJsonArray{
        plugin_obj("comm-native", QJsonArray{version_obj("1.0.0", kSha, QString(), "qt6-gcc-x64")})}));

    auto make_loader = [&](MarketLoader& l) {
        l.official_fetcher = off.fn();
        l.fetcher = net.fn();
        l.cache_dir_override = cache;
        l.topic_overridden = true;
        l.topic_override = "bplc-plugin";
    };
    MarketLoader loader;
    make_loader(loader);
    MarketLoadResult r;
    check(run_load(loader, false, &r), "loader: remote load finished");
    check(r.official_tier == MarketTier::Remote && r.topic_tier == MarketTier::Remote,
          "loader: official and topic both from remote");
    check(r.plugins.size() == 6, "loader: 2 official + 4 community plugins (same name side by side)");
    check(r.topic_source == MarketTopicSource::Live && !r.catalog_error.isEmpty() &&
              r.catalog_url.isEmpty(),
          "loader: catalog unavailable -> live GitHub search, reason recorded");
    check(net.calls.contains(mirror + market_discovery::default_catalog_url()) &&
              net.calls.indexOf(mirror + market_discovery::default_catalog_url()) <
                  net.calls.indexOf(market_discovery::search_url("bplc-plugin")),
          "loader: official catalog tried first, through the official feed's mirror prefix");
    check(r.topic_repo_count == 4, "loader: 4 repos with a JSON market.json (404 / garbage skipped)");
    const MarketPlugin* topo = find(r.plugins, "js-topo");
    check(topo && topo->origin == MarketOrigin::Official && topo->versions[0].version == "1.3.0",
          "loader: official js-topo kept over community impostor");
    const MarketPlugin* ca = find(r.plugins, "comm-a");
    check(ca && ca->repo_url == "https://github.com/r5/p" && ca->versions[0].version == "2.0.0",
          "loader: same-named community plugins ordered by stars (r5 before r1)");
    {
        int n_ca = 0;
        QSet<QString> keys;
        for (const MarketPlugin& p : r.plugins) {
            if (p.name == "comm-a") ++n_ca;
            keys.insert(market_discovery::entry_key(p));
        }
        check(n_ca == 2 && keys.size() == r.plugins.size(),
              "loader: both comm-a listed, every row has a unique entry_key");
    }
    check(ca && ca->source == repo_raw("r5", "p") && ca->mirror_prefix.isEmpty(),
          "loader: community source is the raw URL, no mirror prefix");
    check(net.calls.contains(repo_raw("r2", "p")) && !net.calls.contains(mirror + repo_raw("r2", "p")),
          "loader: community raw market.json never fetched through the mirror");
    {
        const MarketPlugin* lj = find(r.plugins, "lua-diag");
        check(lj && lj->mirror_prefix == mirror,
              "loader: official feed keeps its mirror prefix (unchanged)");
    }
    check(net.calls.contains(market_discovery::search_url("bplc-plugin")),
          "loader: search API not mirrored");
    check(r.dropped.join("|").contains("shadowed by official") &&
              !r.dropped.join("|").contains("comm-a@"),
          "loader: official collision dropped, community same-name kept");
    check(loader.max_in_flight() > 1 && loader.max_in_flight() <= market_discovery::kTopicMaxConcurrent &&
              net.peak <= market_discovery::kTopicMaxConcurrent,
          "loader: concurrent repo fetches bounded by kTopicMaxConcurrent (4)");
    check(QFile::exists(cache + "/official.json") && QFile::exists(cache + "/topic.json"),
          "loader: official and topic cache written");
    check(find(r.plugins, "comm-native") != nullptr, "loader: native community plugin listed");

    // ---------------- 8. TTL 内用缓存,不打 API ----------------
    {
        const int before = net.search_calls;
        MarketLoader l2;   // 新实例:证明来自磁盘缓存而不是内存
        make_loader(l2);
        check(run_load(l2, false, &r), "ttl: load finished");
        check(net.search_calls == before, "ttl: fresh cache, search API not called");
        check(r.topic_tier == MarketTier::Cache && r.topic_error.isEmpty() && r.plugins.size() == 6 &&
                  r.topic_source == MarketTopicSource::Cache,
              "ttl: community plugins served from cache");
        const MarketPlugin* cn = find(r.plugins, "comm-native");
        check(cn && cn->origin == MarketOrigin::Unofficial && cn->repo_url == "https://github.com/r6/p",
              "ttl: cached entries re-tagged Unofficial with repo URL");
        l2.topic_ttl_secs = 0;   // 过期
        check(run_load(l2, false, &r) && net.search_calls == before + 1 && r.topic_tier == MarketTier::Remote,
              "ttl: stale cache triggers remote search");
        check(run_load(l2, true, &r) && net.search_calls == before + 2,
              "ttl: refresh (force) always hits remote");
    }

    // ---------------- 9. 限流:保留上次结果 ----------------
    {
        FakeNet limited = net;
        limited.routes[market_discovery::search_url("bplc-plugin")] =
            fail("rate limited", 403, true);
        MarketLoader l3;
        make_loader(l3);
        l3.fetcher = limited.fn();
        check(run_load(l3, true, &r), "rate limit: load finished");
        check(r.topic_rate_limited && r.topic_tier == MarketTier::Cache && r.plugins.size() == 6,
              "rate limit: community results kept from cache");
        // 无磁盘缓存时保留本会话上次结果
        MarketLoader l4;
        make_loader(l4);
        l4.cache_dir_override = tmp.filePath("l4-cache");
        check(run_load(l4, true, &r) && r.plugins.size() == 6, "rate limit: first load ok (own cache)");
        QDir(tmp.filePath("l4-cache")).removeRecursively();
        l4.fetcher = limited.fn();
        check(run_load(l4, true, &r) && r.topic_tier == MarketTier::Cache && r.plugins.size() == 6 &&
                  r.topic_source == MarketTopicSource::Session,
              "rate limit: no disk cache, previous in-session results kept");
    }

    // ---------------- 10. 官方回落:远端 → 缓存 → 内置 ----------------
    {
        FakeNet down;
        down.routes[kOfficialUrl] = fail("Host not found");
        MarketLoader l5;
        make_loader(l5);
        l5.official_fetcher = down.fn();
        check(run_load(l5, false, &r), "fallback: load finished");
        check(r.official_tier == MarketTier::Cache && !r.official_error.isEmpty(),
              "fallback: official remote down -> disk cache");
        const MarketPlugin* ld = find(r.plugins, "lua-diag");
        check(ld && ld->origin == MarketOrigin::Official && ld->mirror_prefix == mirror,
              "fallback: cached feed keeps source mirror prefix");
        // 缓存里的 source 被改写:不采信,固定为请求的官方地址
        {
            QFile cf(cache + "/official.json");
            QJsonObject co;
            if (cf.open(QIODevice::ReadOnly)) co = QJsonDocument::fromJson(cf.readAll()).object();
            cf.close();
            co["source"] = "https://evil.example/market.json";
            check(cf.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                      cf.write(QJsonDocument(co).toJson()) > 0,
                  "fallback: tamper cached official source");
            cf.close();
            check(run_load(l5, false, &r) && r.official_tier == MarketTier::Cache,
                  "fallback: tampered cache still loads");
            const MarketPlugin* ld2 = find(r.plugins, "lua-diag");
            check(ld2 && ld2->source == kOfficialUrl,
                  "fallback: cached official source fixed to requested feed URL, cache value ignored");
        }
        // 缓存损坏 → 内置
        QFile bad(cache + "/official.json");
        check(bad.open(QIODevice::WriteOnly | QIODevice::Truncate) && bad.write("{broken") > 0,
              "fallback: corrupt official cache");
        bad.close();
        check(run_load(l5, false, &r) && r.official_tier == MarketTier::Embedded,
              "fallback: corrupt cache -> embedded copy");
        const MarketPlugin* et = find(r.plugins, "js-topo");
        check(et && et->origin == MarketOrigin::Official && et->source == kOfficialUrl,
              "fallback: embedded entries are official with official source URL");
        // feed 结构不对(非 plugins 数组)也视为远端失败
        FakeNet weird;
        weird.routes[kOfficialUrl] = ok_body(R"({"updates":[]})");
        l5.official_fetcher = weird.fn();
        check(run_load(l5, false, &r) && r.official_tier == MarketTier::Embedded,
              "fallback: remote body without plugins array treated as failure");
        // 全新缓存目录 + 全部失败 + topic 无缓存 → 内置 + topic None
        FakeNet nothing;
        MarketLoader l6;
        make_loader(l6);
        l6.cache_dir_override = tmp.filePath("empty-cache");
        l6.official_fetcher = down.fn();
        l6.fetcher = nothing.fn();
        check(run_load(l6, true, &r) && r.official_tier == MarketTier::Embedded &&
                  r.topic_tier == MarketTier::None && !r.topic_error.isEmpty(),
              "fallback: offline first run -> embedded official, no community");
    }

    // ---------------- 11. topic 关闭 / 换 topic ----------------
    {
        FakeNet n2 = net;
        n2.search_calls = 0;
        MarketLoader l7;
        make_loader(l7);
        l7.fetcher = n2.fn();
        l7.topic_override = "";
        check(run_load(l7, true, &r) && r.topic_tier == MarketTier::Disabled && n2.search_calls == 0 &&
                  r.plugins.size() == 2,
              "disabled: empty topic -> no search, official only");
        l7.topic_override = "Bad Topic";
        check(run_load(l7, true, &r) && r.topic_tier == MarketTier::Disabled && n2.search_calls == 0,
              "disabled: invalid topic never reaches the API");
        l7.topic_override = "other-topic";   // 缓存是 bplc-plugin 的:不得混用
        check(run_load(l7, false, &r) && n2.search_calls == 1 && r.topic_tier == MarketTier::None,
              "topic change: cache of another topic not reused");
        qputenv("BPLC_MARKET_TOPIC", "");
        MarketLoader l8;
        make_loader(l8);
        l8.topic_overridden = false;
        l8.fetcher = n2.fn();
        check(run_load(l8, true, &r) && r.topic_tier == MarketTier::Disabled && n2.search_calls == 1,
              "disabled: BPLC_MARKET_TOPIC= turns discovery off in the loader");
    }

    // ---------------- 12. 重入:只发最后一轮 ----------------
    {
        FakeNet slow;
        slow.delay_ms = 50;
        slow.routes[kOfficialUrl] = ok_body(official_feed);
        MarketLoader l9;
        make_loader(l9);
        l9.official_fetcher = slow.fn();
        l9.topic_override = "";
        int n = 0;
        QObject::connect(&l9, &MarketLoader::loaded, [&](const MarketLoadResult&) { ++n; });
        l9.load(kOfficialUrl, false);
        l9.load(kOfficialUrl, true);
        QEventLoop loop;
        QTimer::singleShot(400, &loop, &QEventLoop::quit);
        loop.exec();
        check(n == 1, "reentry: superseded load does not emit");
    }

    // ---------------- 13. 默认 fetcher:file:// 官方 feed(不联网) ----------------
    {
        qputenv("BPLC_ALLOW_FILE_FEED", "1");
        const QString path = tmp.filePath("feed/market.json");
        QDir().mkpath(tmp.filePath("feed"));
        QFile f(path);
        check(f.open(QIODevice::WriteOnly) && f.write(official_feed) > 0, "default fetcher: write file feed");
        f.close();
        MarketLoader l10;
        l10.cache_dir_override = tmp.filePath("file-cache");
        l10.topic_overridden = true;
        l10.topic_override = "";
        QEventLoop loop;
        MarketLoadResult fr;
        int n = 0;
        QObject::connect(&l10, &MarketLoader::loaded, [&](const MarketLoadResult& x) {
            fr = x;
            ++n;
            loop.quit();
        });
        QTimer::singleShot(5000, &loop, &QEventLoop::quit);
        l10.load(QUrl::fromLocalFile(path).toString(), false);
        if (n == 0) loop.exec();
        check(n == 1 && fr.official_tier == MarketTier::Remote && fr.plugins.size() == 2,
              "default fetcher: file:// feed loaded as remote");
        qputenv("BPLC_ALLOW_FILE_FEED", "0");
        n = 0;
        l10.load(QStringLiteral("ftp://example.invalid/market.json"), false);
        if (n == 0) loop.exec();
        check(n == 1 && fr.official_tier == MarketTier::Cache,
              "default fetcher: disallowed scheme rejected, falls back to cache");
    }

    // ---------------- 14. 聚合目录 community.json:解析与校验 ----------------
    const QString kCat = market_discovery::default_catalog_url();
    const QJsonArray good_entries{plugin_obj("cat-a", QJsonArray{version_obj("1.0.0")})};
    {
        check(kCat == "https://raw.githubusercontent.com/aron566/BPLC_Plugin_Market/dist/community.json" &&
                  market_discovery::is_official_catalog_url(kCat) &&
                  !market_discovery::is_official_catalog_url("https://cat.example/c.json"),
              "catalog: default URL is the official market repo dist/community.json");
        check(market_discovery::catalog_urls() == QStringList{kCat}, "catalog: default source list");
        qputenv("BPLC_MARKET_CATALOG", "https://cat.example/c.json");
        check(market_discovery::catalog_urls() == QStringList({"https://cat.example/c.json", kCat}),
              "catalog: BPLC_MARKET_CATALOG prepends a URL");
        qputenv("BPLC_MARKET_CATALOG", "OFF");
        check(market_discovery::catalog_urls().isEmpty(), "catalog: BPLC_MARKET_CATALOG=off forces live search");
        qunsetenv("BPLC_MARKET_CATALOG");

        const qint64 now = QDateTime::currentSecsSinceEpoch();
        const QJsonArray items{
            cat_item("one", "r", 1, good_entries),
            cat_item("five", "r", 5, good_entries, "dev/v2"),
            cat_item("three", "r", 3, good_entries),
            cat_item("../x", "r", 99, good_entries),                                   // 非法 owner
            cat_item("evil", "r", 98, good_entries, "main", "https://evil.example/market.json"), // source 非推导
            cat_item("aron566", "BPLC_Plugin_Market", 97, good_entries),               // 官方仓
            cat_item("FIVE", "R", 96, good_entries, "dev/v2"),                         // 重复仓
            cat_item("liar", "r", 95, good_entries, "main", QString(), "someone"),     // owner 字段不符
            cat_item("badbr", "r", 94, good_entries, "a/../b")};                       // 非法分支
        QList<MarketTopicRepo> repos;
        QList<QByteArray> feeds;
        QString err;
        check(market_discovery::parse_catalog(catalog_bytes(items), "bplc-plugin", now, &repos, &feeds, &err) &&
                  err.isEmpty(),
              "catalog: valid catalog accepted");
        check(repos.size() == 3 && feeds.size() == 3,
              "catalog: unsafe owner / non-derived source / official / duplicate / owner mismatch / bad branch skipped");
        check(repos.size() == 3 && repos[0].owner == "five" && repos[1].owner == "three" &&
                  repos[2].owner == "one" && repos[0].stars == 5 && repos[0].default_branch == "dev/v2",
              "catalog: repositories sorted by stars desc");
        check(repos.size() == 3 && repos[0].html_url == "https://github.com/five/r" &&
                  market_discovery::raw_market_url(repos[0]) ==
                      "https://raw.githubusercontent.com/five/r/dev/v2/market.json",
              "catalog: repo page and raw source rebuilt from repo");
        check(feeds.size() == 3 &&
                  market_discovery::parse_unofficial(feeds[0], repos[0],
                                                     market_discovery::raw_market_url(repos[0]), nullptr)
                          .size() == 1,
              "catalog: entries handed to parse_unofficial as a market.json feed");
        auto rejected = [&](const QByteArray& b, const char* needle) {
            QList<MarketTopicRepo> rr;
            QString e;
            const bool ok = market_discovery::parse_catalog(b, "bplc-plugin", now, &rr, nullptr, &e);
            return !ok && rr.isEmpty() && e.contains(QLatin1String(needle));
        };
        const QJsonArray one{cat_item("one", "r", 1, good_entries)};
        check(rejected(catalog_bytes(one, 60, 2), "version"), "catalog: version != 1 rejected");
        check(rejected(catalog_bytes(one, 60, 1, "other-topic"), "topic"), "catalog: topic mismatch rejected");
        check(rejected(catalog_bytes(one, 49 * 3600), "48 h"), "catalog: generated older than 48 h rejected");
        check(market_discovery::parse_catalog(catalog_bytes(one, 47 * 3600), "bplc-plugin", now, nullptr,
                                              nullptr, &err),
              "catalog: generated 47 h ago still accepted");
        check(rejected(catalog_bytes(one, -2 * 3600), "future"), "catalog: generated in the future rejected");
        check(rejected(catalog_bytes(QJsonArray{}), "empty"), "catalog: empty plugins rejected");
        check(rejected(R"({"version":1,"topic":"bplc-plugin","plugins":[{}]})", "generated"),
              "catalog: missing generated rejected");
        check(rejected("<html>", "JSON"), "catalog: non-JSON rejected");
        check(rejected(catalog_bytes(QJsonArray{cat_item("evil", "r", 1, good_entries, "main",
                                                         "https://evil.example/m.json")}),
                       "no valid repository"),
              "catalog: no valid repository rejected as a whole");
    }

    // ---------------- 15. 聚合目录优先 → 实时搜索 → 缓存(加载器) ----------------
    {
        const QJsonArray cat_items{
            cat_item("alice", "a", 2,
                     QJsonArray{plugin_obj("comm-a", QJsonArray{version_obj("1.0.0")}),
                                plugin_obj("comm-nosha", QJsonArray{version_obj("1.0.0", "")})}),
            cat_item("bob", "b", 9,
                     QJsonArray{plugin_obj("comm-a", QJsonArray{version_obj("2.0.0")}),
                                plugin_obj("js-topo", QJsonArray{version_obj("9.9.9")})})};
        FakeNet cnet;
        cnet.routes[mirror + kCat] = ok_body(catalog_bytes(cat_items));
        const QString ccache = tmp.filePath("catalog-cache");
        MarketLoader lc;
        make_loader(lc);
        lc.fetcher = cnet.fn();
        lc.cache_dir_override = ccache;
        check(run_load(lc, true, &r) && r.topic_source == MarketTopicSource::Catalog &&
                  r.topic_tier == MarketTier::Remote && r.catalog_url == kCat,
              "catalog loader: community plugins from the aggregated catalog");
        check(cnet.search_calls == 0 &&
                  cnet.calls == QStringList({market_discovery::anchor_url(), mirror + kCat}),
              "catalog loader: no GitHub search and no per-repo fetch when catalog is valid");
        check(r.plugins.size() == 4 && r.topic_repo_count == 2,
              "catalog loader: 2 official + 2 same-named community entries");
        const MarketPlugin* first = find(r.plugins, "comm-a");
        check(first && first->repo_url == "https://github.com/bob/b" && first->origin == MarketOrigin::Unofficial &&
                  first->author == "bob" && first->mirror_prefix.isEmpty() &&
                  first->source == "https://raw.githubusercontent.com/bob/b/main/market.json",
              "catalog loader: stars order, re-tagged Unofficial, author=owner, raw source, no mirror");
        check(r.dropped.join("|").contains("comm-nosha@alice/a") &&
                  r.dropped.join("|").contains("shadowed by official"),
              "catalog loader: entries re-validated exactly like live discovery");
        {
            QFile cf(ccache + "/topic.json");
            QJsonObject co;
            if (cf.open(QIODevice::ReadOnly)) co = QJsonDocument::fromJson(cf.readAll()).object();
            check(co.value("via").toString() == "catalog" && co.value("repos").toArray().size() == 2,
                  "catalog loader: catalog result written to topic cache");
        }
        // 过期目录 → 实时搜索
        FakeNet snet;
        snet.routes[mirror + kCat] = ok_body(catalog_bytes(cat_items, 72 * 3600));
        snet.routes[market_discovery::search_url("bplc-plugin")] =
            ok_body(search_bytes(QJsonArray{repo_item("r2", "p")}));
        snet.routes[repo_raw("r2", "p")] = net.routes.value(repo_raw("r2", "p"));
        lc.fetcher = snet.fn();
        check(run_load(lc, true, &r) && r.topic_source == MarketTopicSource::Live &&
                  r.catalog_error.contains("48 h") && snet.search_calls == 1 &&
                  find(r.plugins, "comm-b") != nullptr,
              "catalog loader: stale catalog -> live GitHub search");
        check(snet.calls.indexOf(market_discovery::anchor_url()) == 0 &&
                  snet.calls.indexOf(mirror + kCat) == 1 &&
                  snet.calls.indexOf(market_discovery::search_url("bplc-plugin")) == 2,
              "catalog loader: fallback order catalog -> search");
        // 目录与搜索都失败 → 磁盘缓存
        FakeNet dead;
        lc.fetcher = dead.fn();
        check(run_load(lc, true, &r) && r.topic_source == MarketTopicSource::Cache &&
                  r.topic_tier == MarketTier::Cache && find(r.plugins, "comm-b") != nullptr,
              "catalog loader: catalog and search down -> disk cache");
        // 全新目录、全部失败 → 无社区
        MarketLoader le;
        make_loader(le);
        le.fetcher = dead.fn();
        le.cache_dir_override = tmp.filePath("catalog-empty");
        check(run_load(le, true, &r) && r.topic_source == MarketTopicSource::None &&
                  r.topic_tier == MarketTier::None && r.plugins.size() == 2,
              "catalog loader: nothing reachable, no cache -> no community entries");
        // BPLC_MARKET_CATALOG=off:不请求目录,直接实时搜索
        qputenv("BPLC_MARKET_CATALOG", "off");
        FakeNet onet = snet;
        onet.calls.clear();
        onet.search_calls = 0;
        lc.fetcher = onet.fn();
        check(run_load(lc, true, &r) && r.topic_source == MarketTopicSource::Live &&
                  r.catalog_error == "off" && !onet.calls.contains(mirror + kCat) && onet.search_calls == 1,
              "catalog loader: BPLC_MARKET_CATALOG=off skips the catalog");
        // 前插地址:先试、不走镜像;有效即用
        const QString custom = QStringLiteral("https://cat.example/c.json");
        qputenv("BPLC_MARKET_CATALOG", custom.toUtf8());
        FakeNet pnet;
        pnet.routes[custom] = ok_body(catalog_bytes(QJsonArray{cat_item(
            "carol", "c", 1, QJsonArray{plugin_obj("comm-c", QJsonArray{version_obj("1.0.0")})})}));
        lc.fetcher = pnet.fn();
        check(run_load(lc, true, &r) && r.topic_source == MarketTopicSource::Catalog &&
                  r.catalog_url == custom &&
                  pnet.calls == QStringList({market_discovery::anchor_url(), custom}) &&
                  find(r.plugins, "comm-c") != nullptr,
              "catalog loader: prepended catalog tried first, never mirrored");
        // 前插地址无效 → 退到官方目录
        FakeNet qnet;
        qnet.routes[custom] = ok_body("{}");
        qnet.routes[mirror + kCat] = ok_body(catalog_bytes(cat_items));
        lc.fetcher = qnet.fn();
        check(run_load(lc, true, &r) && r.catalog_url == kCat &&
                  qnet.calls == QStringList({market_discovery::anchor_url(), custom, mirror + kCat}),
              "catalog loader: invalid prepended catalog falls through to the official catalog");
        qunsetenv("BPLC_MARKET_CATALOG");
    }

    // ---------------- 16. 官方校验锚定(Magpie 式) ----------------
    {
        const QString kAnchor = market_discovery::anchor_url();
        check(kAnchor == "https://market.aron566.dpdns.org/api/manifest",
              "anchor: default manifest URL is the official verification server");
        qputenv("BPLC_MARKET_ANCHOR_URL", "off");
        check(market_discovery::anchor_url().isEmpty(), "anchor: BPLC_MARKET_ANCHOR_URL=off disables");
        // D6:覆盖地址强制 https,http/畸形拒绝并明示,off/空除外
        qputenv("BPLC_MARKET_ANCHOR_URL", "https://anchor.example/manifest");
        const bool https_ok =
            market_discovery::anchor_url() ==
                "https://anchor.example/manifest" &&
            market_discovery::anchor_url_error().isEmpty();
        qputenv("BPLC_MARKET_ANCHOR_URL", "http://anchor.example/manifest");
        const bool http_rejected =
            market_discovery::anchor_url().isEmpty() &&
            market_discovery::anchor_url_error().contains(
                QStringLiteral("https")) &&
            market_discovery::anchor_url_error().contains(
                QStringLiteral("http://anchor.example/manifest"));
        qputenv("BPLC_MARKET_ANCHOR_URL", "not a url");
        const bool malformed_rejected =
            market_discovery::anchor_url().isEmpty() &&
            !market_discovery::anchor_url_error().isEmpty();
        qputenv("BPLC_MARKET_ANCHOR_URL", "");
        const bool empty_default =
            market_discovery::anchor_url() == kAnchor &&
            market_discovery::anchor_url_error().isEmpty();
        check(https_ok && http_rejected && malformed_rejected &&
                  empty_default,
              "anchor: https override accepted, http/malformed rejected "
              "with reason, empty uses default");
        qunsetenv("BPLC_MARKET_ANCHOR_URL");
        check(market_discovery::sha256_hex(QByteArray()) ==
                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
              "anchor: sha256_hex matches the empty-input vector");

        auto manifest_bytes = [](const QJsonValue& feed_sha, const QJsonValue& comm_sha,
                                 const QString& feed_url = kOfficialUrl,
                                 const QString& comm_url = QString()) {
            return QJsonDocument(QJsonObject{
                {"version", 1},
                {"generated_at", "2026-12-25T00:00:00Z"},
                {"feed", QJsonObject{{"url", feed_url}, {"sha256", feed_sha}}},
                {"community", QJsonObject{{"url", comm_url.isEmpty()
                                                      ? market_discovery::default_catalog_url()
                                                      : comm_url},
                                          {"sha256", comm_sha}}},
                {"packages", QJsonArray{}}})
                .toJson();
        };
        // 清单解析:已发布 / 未发布(null)/ 畸形
        {
            MarketAnchorManifest m;
            QString err;
            const QString sha = market_discovery::sha256_hex(official_feed);
            check(market_discovery::parse_anchor_manifest(
                      manifest_bytes(sha, QJsonValue::Null), &m, &err) &&
                      m.feed_sha256 == sha && m.community_sha256.isEmpty() &&
                      m.feed_url == kOfficialUrl,
                  "anchor: manifest parses, null sha256 = unpublished");
            check(!market_discovery::parse_anchor_manifest(
                      manifest_bytes(QStringLiteral("xyz"), QJsonValue::Null), &m, &err) &&
                      !err.isEmpty(),
                  "anchor: malformed sha256 rejected");
            check(!market_discovery::parse_anchor_manifest("not json", &m, &err),
                  "anchor: non-JSON manifest rejected");
            check(!market_discovery::parse_anchor_manifest(
                      R"({"version":2,"feed":{},"community":{}})", &m, &err),
                  "anchor: manifest version != 1 rejected");
            // prev_sha256 可选:解析保留,畸形整体拒绝
            const QByteArray with_prev = QJsonDocument(QJsonObject{
                {"version", 1},
                {"feed", QJsonObject{{"url", kOfficialUrl},
                                     {"sha256", sha},
                                     {"prev_sha256", QString(64, QLatin1Char('a'))}}},
                {"community", QJsonObject{{"url", market_discovery::default_catalog_url()},
                                          {"sha256", QJsonValue::Null}}}})
                                             .toJson();
            check(market_discovery::parse_anchor_manifest(with_prev, &m, &err) &&
                      m.feed_prev_sha256 == QString(64, QLatin1Char('a')) &&
                      m.community_prev_sha256.isEmpty(),
                  "anchor: prev_sha256 parsed, absent prev stays empty");
            const QByteArray bad_prev = QJsonDocument(QJsonObject{
                {"version", 1},
                {"feed", QJsonObject{{"url", kOfficialUrl},
                                     {"sha256", sha},
                                     {"prev_sha256", QStringLiteral("xyz")}}},
                {"community", QJsonObject{{"url", market_discovery::default_catalog_url()},
                                          {"sha256", QJsonValue::Null}}}})
                                            .toJson();
            check(!market_discovery::parse_anchor_manifest(bad_prev, &m, &err),
                  "anchor: malformed prev_sha256 rejected");
        }

        const QByteArray cat_body = catalog_bytes(QJsonArray{cat_item(
            "alice", "a", 2,
            QJsonArray{plugin_obj("comm-a", QJsonArray{version_obj("1.0.0")})})});
        const QString feed_sha = market_discovery::sha256_hex(official_feed);
        const QString cat_sha = market_discovery::sha256_hex(cat_body);
        auto anchor_loader = [&](MarketLoader& l, FakeNet& anet, const QString& cdir) {
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = cdir;
        };

        // 场景一:锚定通过(feed 与目录都经镜像下载,字节对上官方清单)
        {
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest_bytes(feed_sha, cat_sha));
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader la;
            anchor_loader(la, anet, tmp.filePath("anchor-ok-cache"));
            check(run_load(la, true, &r) && r.official_tier == MarketTier::Remote &&
                      r.topic_source == MarketTopicSource::Catalog,
                  "anchor ok: feed and catalog load as before");
            check(r.official_anchor == MarketAnchorState::Verified &&
                      r.catalog_anchor == MarketAnchorState::Verified &&
                      r.anchor_error.isEmpty(),
                  "anchor ok: both files verified against the official manifest");
            check(anet.calls.first() == kAnchor && !anet.calls.contains(mirror + kAnchor),
                  "anchor ok: manifest fetched first, direct, never mirrored");
            check(find(r.plugins, "comm-a") != nullptr && find(r.plugins, "lua-diag") != nullptr,
                  "anchor ok: official and community entries listed");
        }

        // 场景一b:双哈希——清单 current 已更新、CDN 仍发上一版字节,
        // 对上 prev 即 Verified,不误判篡改
        {
            FakeNet anet;
            const QByteArray manifest = QJsonDocument(QJsonObject{
                {"version", 1},
                {"feed", QJsonObject{{"url", kOfficialUrl},
                                     {"sha256", QString(64, QLatin1Char('b'))},
                                     {"prev_sha256", feed_sha}}},
                {"community",
                 QJsonObject{{"url", market_discovery::default_catalog_url()},
                             {"sha256", QString(64, QLatin1Char('c'))},
                             {"prev_sha256", cat_sha}}}})
                                            .toJson();
            anet.routes[kAnchor] = ok_body(manifest);
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader lp;
            anchor_loader(lp, anet, tmp.filePath("anchor-prev-cache"));
            check(run_load(lp, true, &r) &&
                      r.official_anchor == MarketAnchorState::Verified &&
                      r.catalog_anchor == MarketAnchorState::Verified,
                  "anchor prev: previous-version bytes verify via prev_sha256");
        }

        // 场景二:篡改硬失败——feed 字节与清单不符(镜像改写)
        {
            const QByteArray tampered = feed_bytes(QJsonArray{
                plugin_obj("js-topo", QJsonArray{version_obj("9.9.9")}, "mallory"),
                plugin_obj("evil", QJsonArray{version_obj("1.0.0")}, "mallory")});
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest_bytes(feed_sha, cat_sha));
            anet.routes[mirror + kCat] = ok_body(cat_body);
            FakeNet toff;
            toff.routes[kOfficialUrl] = ok_body(tampered, mirror);
            MarketLoader lb;
            anchor_loader(lb, anet, tmp.filePath("anchor-ok-cache"));  // 缓存里已有好 feed
            lb.official_fetcher = toff.fn();
            check(run_load(lb, true, &r), "anchor tamper feed: load finished");
            check(r.official_anchor == MarketAnchorState::Mismatch &&
                      r.official_tier == MarketTier::Embedded,
                  "anchor tamper feed: hard fail, embedded copy only (cache not used)");
            check(find(r.plugins, "evil") == nullptr,
                  "anchor tamper feed: tampered entries never listed");
            check(r.official_error.contains(feed_sha) &&
                      r.official_error.contains(market_discovery::sha256_hex(tampered)) &&
                      r.official_error.contains(mirror + kOfficialUrl) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(feed_sha) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(market_discovery::sha256_hex(tampered)) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(mirror + kOfficialUrl),
                  "anchor tamper feed: status notes show expected / actual / source");
            check(r.catalog_anchor == MarketAnchorState::Verified &&
                      find(r.plugins, "comm-a") != nullptr,
                  "anchor tamper feed: catalog still anchored and listed");
        }

        // 场景二b:篡改硬失败——聚合目录字节与清单不符,不回落实时搜索/缓存
        {
            const QByteArray tampered_cat = catalog_bytes(QJsonArray{cat_item(
                "mallory", "a", 99,
                QJsonArray{plugin_obj("comm-evil", QJsonArray{version_obj("1.0.0")})})});
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest_bytes(feed_sha, cat_sha));
            anet.routes[mirror + kCat] = ok_body(tampered_cat);
            anet.routes[market_discovery::search_url("bplc-plugin")] =
                ok_body(search_bytes(QJsonArray{repo_item("r2", "p")}));
            anet.routes[repo_raw("r2", "p")] = net.routes.value(repo_raw("r2", "p"));
            MarketLoader lc2;
            anchor_loader(lc2, anet, tmp.filePath("anchor-ok-cache"));  // 有 topic 缓存也不用
            check(run_load(lc2, true, &r), "anchor tamper catalog: load finished");
            check(r.catalog_anchor == MarketAnchorState::Mismatch &&
                      r.topic_tier == MarketTier::None &&
                      r.topic_source == MarketTopicSource::None,
                  "anchor tamper catalog: hard fail, no community entries");
            check(anet.search_calls == 0 && find(r.plugins, "comm-evil") == nullptr &&
                      find(r.plugins, "comm-a") == nullptr,
                  "anchor tamper catalog: no live-search or cache fallback");
            check(r.catalog_error.contains(cat_sha) &&
                      r.catalog_error.contains(market_discovery::sha256_hex(tampered_cat)) &&
                      r.catalog_error.contains(mirror + kCat) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(cat_sha) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(market_discovery::sha256_hex(tampered_cat)) &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(mirror + kCat),
                  "anchor tamper catalog: status notes show expected / actual / source");
            check(r.official_anchor == MarketAnchorState::Verified &&
                      find(r.plugins, "lua-diag") != nullptr,
                  "anchor tamper catalog: official feed unaffected");
        }

        // 场景三:服务器不可达 → 回落现状并明示未锚定
        {
            FakeNet anet;
            anet.routes[kAnchor] = fail("Host not found");
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader ld;
            anchor_loader(ld, anet, tmp.filePath("anchor-down-cache"));
            check(run_load(ld, true, &r) && r.official_tier == MarketTier::Remote &&
                      r.topic_source == MarketTopicSource::Catalog &&
                      find(r.plugins, "comm-a") != nullptr,
                  "anchor down: status-quo loading still works");
            const bool down_unanchored =
                r.official_anchor == MarketAnchorState::Unanchored &&
                r.catalog_anchor == MarketAnchorState::Unanchored &&
                r.anchor_error.contains(QStringLiteral("未锚定"));
            // D6:http 锚定地址不拉取,状态行明示拒绝(不冒充关闭/不可达)
            qputenv("BPLC_MARKET_ANCHOR_URL",
                    "http://anchor.example/manifest");
            FakeNet hnet;
            hnet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader lh;
            anchor_loader(lh, hnet, tmp.filePath("anchor-http-cache"));
            const bool http_ok = run_load(lh, true, &r);
            qunsetenv("BPLC_MARKET_ANCHOR_URL");
            check(down_unanchored && http_ok &&
                      r.official_tier == MarketTier::Remote &&
                      !hnet.calls.contains(
                          QStringLiteral("http://anchor.example/manifest")) &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" "))
                          .contains(QStringLiteral("只允许 https")),
                  "anchor down/http: explicitly unanchored, http never "
                  "fetched and rejection shown in status notes");
        }

        // 未发布(sha256 null,当前服务器现状)→ 回落现状并明示未锚定
        {
            FakeNet anet;
            anet.routes[kAnchor] =
                ok_body(manifest_bytes(QJsonValue::Null, QJsonValue::Null));
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader le2;
            anchor_loader(le2, anet, tmp.filePath("anchor-unpub-cache"));
            check(run_load(le2, true, &r) && r.official_tier == MarketTier::Remote &&
                      r.topic_source == MarketTopicSource::Catalog,
                  "anchor unpublished: status-quo loading still works");
            check(r.official_anchor == MarketAnchorState::Unanchored &&
                      r.catalog_anchor == MarketAnchorState::Unanchored &&
                      r.anchor_error.contains(QStringLiteral("未发布")),
                  "anchor unpublished: explicitly unanchored (not published)");
        }

        // 清单地址与实际文件不一致(清单指向另一文件)→ 不锚定,不误杀
        {
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest_bytes(
                feed_sha, cat_sha,
                QStringLiteral("https://example.invalid/other/feed.json")));
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader lf;
            anchor_loader(lf, anet, tmp.filePath("anchor-url-cache"));
            check(run_load(lf, true, &r) && r.official_tier == MarketTier::Remote &&
                      find(r.plugins, "lua-diag") != nullptr,
                  "anchor url mismatch: feed still loads (no false hard fail)");
            check(r.official_anchor == MarketAnchorState::Unanchored &&
                      r.anchor_error.contains(QStringLiteral("不一致")) &&
                      r.catalog_anchor == MarketAnchorState::Verified,
                  "anchor url mismatch: feed unanchored with reason, catalog verified");
        }
    }

    // ---------------- 17. 状态行区分 + 缓存锚定标记 ----------------
    {
        const QString kAnchor = market_discovery::anchor_url();
        const QByteArray cat_body = catalog_bytes(QJsonArray{cat_item(
            "alice", "a", 2,
            QJsonArray{plugin_obj("comm-a", QJsonArray{version_obj("1.0.0")})})});
        const QString feed_sha = market_discovery::sha256_hex(official_feed);
        const QString cat_sha = market_discovery::sha256_hex(cat_body);
        auto manifest2 = [](const QJsonValue& fsha, const QJsonValue& csha) {
            return QJsonDocument(QJsonObject{
                {"version", 1},
                {"generated_at", "2026-12-25T00:00:00Z"},
                {"feed", QJsonObject{{"url", kOfficialUrl}, {"sha256", fsha}}},
                {"community",
                 QJsonObject{{"url", market_discovery::default_catalog_url()},
                             {"sha256", csha}}},
                {"packages", QJsonArray{}}})
                .toJson();
        };
        auto notes_of = [](const MarketLoadResult& x) {
            return market_discovery::anchor_status_notes(x).join(QStringLiteral(" · "));
        };
        auto read_json = [](const QString& path) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return QJsonObject();
            return QJsonDocument::fromJson(f.readAll()).object();
        };
        auto write_json = [](const QString& path, const QJsonObject& o) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) &&
                   f.write(QJsonDocument(o).toJson()) > 0;
        };

        // 纯函数组合:会话/未锚定缓存/一方锚定不概括另一方/不一致分开点名
        {
            MarketLoadResult x;
            x.official_anchor = MarketAnchorState::Verified;
            x.topic_source = MarketTopicSource::Session;
            check(notes_of(x).contains(QStringLiteral("官方列表校验已锚定")) &&
                      notes_of(x).contains(QStringLiteral("未在本轮锚定校验")) &&
                      !notes_of(x).contains(QStringLiteral("社区插件缓存校验已锚定")),
                  "status notes: session community never shown anchored");
            x.topic_source = MarketTopicSource::Cache;
            x.community_anchor_error = QStringLiteral("社区插件来自缓存，未锚定校验");
            check(notes_of(x).contains(QStringLiteral("社区插件来自缓存，未锚定校验")) &&
                      !notes_of(x).contains(QStringLiteral("服务不可达")),
                  "status notes: unanchored cache labelled, no unreachable claim");
            x.official_anchor = MarketAnchorState::Unanchored;
            x.official_anchor_error = QStringLiteral("官方列表未锚定校验");
            x.topic_source = MarketTopicSource::Catalog;
            x.catalog_url = kCat;
            x.catalog_anchor = MarketAnchorState::Verified;
            x.community_anchor_error.clear();
            check(notes_of(x).contains(QStringLiteral("官方列表未锚定校验")) &&
                      notes_of(x).contains(QStringLiteral("社区聚合目录校验已锚定")),
                  "status notes: catalog anchored does not cover the official list");
            x.catalog_anchor = MarketAnchorState::Mismatch;
            check(notes_of(x).contains(QStringLiteral("社区聚合目录校验不一致")) &&
                      notes_of(x).contains(QStringLiteral("官方列表未锚定校验")),
                  "status notes: catalog mismatch named separately");
        }

        // 线上形态:feed 已发布、community 未发布(null),目录不存在 -> 实时搜索
        {
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest2(feed_sha, QJsonValue::Null));
            anet.routes[market_discovery::search_url("bplc-plugin")] =
                ok_body(search_bytes(QJsonArray{repo_item("r2", "p")}));
            anet.routes[repo_raw("r2", "p")] = net.routes.value(repo_raw("r2", "p"));
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = tmp.filePath("anchor-live-cache");
            check(run_load(l, true, &r) && r.official_anchor == MarketAnchorState::Verified &&
                      r.topic_source == MarketTopicSource::Live &&
                      r.catalog_anchor == MarketAnchorState::Unanchored,
                  "anchor live: feed verified, community from live search unanchored");
            check(notes_of(r).contains(QStringLiteral("官方列表校验已锚定")) &&
                      notes_of(r).contains(QStringLiteral("社区插件来自实时搜索，未经官方校验锚定")) &&
                      !notes_of(r).contains(QStringLiteral("社区聚合目录校验已锚定")) &&
                      !notes_of(r).contains(QStringLiteral("服务不可达")),
                  "anchor live: status separates feed anchored from live community");
        }

        // 自定义聚合目录命中:如实标注,不误报服务不可达;其缓存回落同口径
        {
            const QString custom = QStringLiteral("https://cat.example/c.json");
            qputenv("BPLC_MARKET_CATALOG", custom.toUtf8());
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest2(feed_sha, cat_sha));
            anet.routes[custom] = ok_body(catalog_bytes(QJsonArray{cat_item(
                "carol", "c", 1,
                QJsonArray{plugin_obj("comm-c", QJsonArray{version_obj("1.0.0")})})}));
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = tmp.filePath("anchor-custom-cache");
            check(run_load(l, true, &r) && r.topic_source == MarketTopicSource::Catalog &&
                      r.catalog_custom && r.catalog_url == custom &&
                      r.catalog_anchor == MarketAnchorState::Unanchored &&
                      r.official_anchor == MarketAnchorState::Verified,
                  "anchor custom: custom catalog hit, unanchored, feed still verified");
            check(notes_of(r).contains(QStringLiteral("官方列表校验已锚定")) &&
                      notes_of(r).contains(QStringLiteral("社区插件来自自定义聚合目录，未经官方校验锚定")) &&
                      !notes_of(r).contains(QStringLiteral("服务不可达")),
                  "anchor custom: status labels custom catalog, never unreachable");
            qunsetenv("BPLC_MARKET_CATALOG");
            FakeNet dead;
            dead.routes[kAnchor] = ok_body(manifest2(feed_sha, cat_sha));
            l.fetcher = dead.fn();
            check(run_load(l, true, &r) && r.topic_source == MarketTopicSource::Cache &&
                      r.catalog_custom && !r.topic_cache_anchored &&
                      find(r.plugins, "comm-c") != nullptr,
                  "anchor custom: custom catalog cache fallback stays unanchored");
            check(notes_of(r).contains(QStringLiteral("自定义聚合目录缓存")) &&
                      !notes_of(r).contains(QStringLiteral("服务不可达")) &&
                      !notes_of(r).contains(QStringLiteral("社区插件缓存校验已锚定")),
                  "anchor custom: cache status labels custom origin, never unreachable");
        }

        // 已锚定缓存:标记落盘,远端失败回落复核通过才显示已锚定
        const QString recheck_cache = tmp.filePath("anchor-recheck-cache");
        {
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest2(feed_sha, cat_sha));
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = recheck_cache;
            check(run_load(l, true, &r) &&
                      r.official_anchor == MarketAnchorState::Verified &&
                      r.catalog_anchor == MarketAnchorState::Verified,
                  "anchor cache: anchored load before cache fallback");
            const QJsonObject oc = read_json(recheck_cache + "/official.json");
            const QJsonObject tc = read_json(recheck_cache + "/topic.json");
            check(oc.value("feed_anchor").toString() == "verified" &&
                      oc.value("feed_sha256").toString() == feed_sha &&
                      !oc.value("feed_bytes_b64").toString().isEmpty() &&
                      tc.value("catalog_anchor").toString() == "verified" &&
                      tc.value("catalog_sha256").toString() == cat_sha &&
                      tc.value("catalog_url").toString() == kCat &&
                      !tc.value("catalog_bytes_b64").toString().isEmpty(),
                  "anchor cache: caches store original bytes, sha256 and anchor mark");

            FakeNet down;
            down.routes[kAnchor] = ok_body(manifest2(feed_sha, cat_sha));
            FakeNet off_down;
            off_down.routes[kOfficialUrl] = fail("connection refused");
            MarketLoader l2;
            make_loader(l2);
            l2.fetcher = down.fn();
            l2.official_fetcher = off_down.fn();
            l2.cache_dir_override = recheck_cache;
            check(run_load(l2, true, &r) && r.official_tier == MarketTier::Cache &&
                      r.official_anchor == MarketAnchorState::Verified &&
                      r.topic_source == MarketTopicSource::Cache &&
                      r.topic_cache_anchored &&
                      r.catalog_anchor == MarketAnchorState::Verified,
                  "anchor cache: remote down, marked caches rechecked anchored");
            check(notes_of(r).contains(QStringLiteral("官方列表校验已锚定（缓存复核）")) &&
                      notes_of(r).contains(QStringLiteral("社区插件缓存校验已锚定（缓存复核）")),
                  "anchor cache: status shows cache-rechecked anchoring per side");

            // 校验服务不可达时,下载时已锚定的标记复核仍可显示已锚定
            FakeNet anchor_down;
            anchor_down.routes[kAnchor] = fail("Host not found");
            l2.fetcher = anchor_down.fn();
            check(run_load(l2, true, &r) &&
                      r.official_anchor == MarketAnchorState::Verified &&
                      r.topic_cache_anchored,
                  "anchor cache: verified mark holds when verification is unreachable");

            // 本轮清单已发布但与缓存不一致(缓存已旧/被改):降为未锚定明示
            FakeNet moved;
            moved.routes[kAnchor] = ok_body(manifest2(
                market_discovery::sha256_hex(QByteArray("new feed")),
                market_discovery::sha256_hex(QByteArray("new catalog"))));
            l2.fetcher = moved.fn();
            check(run_load(l2, true, &r) && r.official_tier == MarketTier::Cache &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      r.topic_source == MarketTopicSource::Cache &&
                      !r.topic_cache_anchored &&
                      r.catalog_anchor == MarketAnchorState::Unanchored,
                  "anchor cache: cache differing from current manifest unanchored");
            check(notes_of(r).contains(QStringLiteral("官方列表缓存与当前官方校验清单不一致")) &&
                      notes_of(r).contains(QStringLiteral("社区插件缓存与当前官方校验清单不一致")) &&
                      !notes_of(r).contains(QStringLiteral("已锚定（缓存复核）")),
                  "anchor cache: status names manifest difference, no anchored claim");

            // 篡改缓存条目表不影响已锚定缓存:条目由标记的原始字节重解析
            QJsonObject tc2 = read_json(recheck_cache + "/topic.json");
            tc2["repos"] = QJsonArray{QJsonObject{
                {"owner", "mallory"}, {"name", "x"}, {"default_branch", "main"},
                {"stars", 99},
                {"feed", QJsonDocument::fromJson(feed_bytes(QJsonArray{
                             plugin_obj("comm-evil", QJsonArray{version_obj("1.0.0")})}))
                             .object()}}};
            check(write_json(recheck_cache + "/topic.json", tc2),
                  "anchor cache: tamper cached topic entries");
            l2.fetcher = down.fn();
            check(run_load(l2, true, &r) && r.topic_cache_anchored &&
                      find(r.plugins, "comm-a") != nullptr &&
                      find(r.plugins, "comm-evil") == nullptr,
                  "anchor cache: entries re-derived from marked bytes, tampering ignored");

            // 篡改标记字节:缓存拒用,不冒充已锚定
            QJsonObject tc3 = read_json(recheck_cache + "/topic.json");
            tc3["catalog_bytes_b64"] =
                QString::fromLatin1(QByteArray("tampered").toBase64());
            check(write_json(recheck_cache + "/topic.json", tc3),
                  "anchor cache: tamper marked catalog bytes");
            MarketLoader l3;
            make_loader(l3);
            l3.fetcher = down.fn();
            l3.official_fetcher = off_down.fn();
            l3.cache_dir_override = recheck_cache;
            check(run_load(l3, true, &r) && r.topic_source == MarketTopicSource::None &&
                      !r.topic_cache_anchored &&
                      find(r.plugins, "comm-a") == nullptr,
                  "anchor cache: mark mismatch rejects topic cache");
            QJsonObject oc2 = read_json(recheck_cache + "/official.json");
            oc2["feed_bytes_b64"] =
                QString::fromLatin1(QByteArray("tampered").toBase64());
            check(write_json(recheck_cache + "/official.json", oc2),
                  "anchor cache: tamper marked feed bytes");
            check(run_load(l3, true, &r) && r.official_tier == MarketTier::Embedded &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      notes_of(r).contains(QStringLiteral("缓存校验标记不一致")),
                  "anchor cache: mark mismatch rejects official cache to embedded");
        }

        // 未锚定标记缓存:回落照常可用,状态明示未锚定
        {
            FakeNet anet;
            anet.routes[kAnchor] = fail("Host not found");
            anet.routes[mirror + kCat] = ok_body(cat_body);
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = tmp.filePath("anchor-unmarked-cache");
            check(run_load(l, true, &r) &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      r.catalog_anchor == MarketAnchorState::Unanchored,
                  "anchor cache: unanchored load writes unanchored marks");
            FakeNet off_down;
            off_down.routes[kOfficialUrl] = fail("connection refused");
            FakeNet all_down;
            all_down.routes[kAnchor] = fail("Host not found");
            l.fetcher = all_down.fn();
            l.official_fetcher = off_down.fn();
            check(run_load(l, true, &r) && r.official_tier == MarketTier::Cache &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      r.topic_source == MarketTopicSource::Cache &&
                      !r.topic_cache_anchored &&
                      find(r.plugins, "comm-a") != nullptr,
                  "anchor cache: unanchored marked cache fallback usable, unanchored");
            check(notes_of(r).contains(QStringLiteral("官方列表来自缓存，未锚定校验")) &&
                      notes_of(r).contains(QStringLiteral("社区插件来自缓存，未锚定校验")) &&
                      !notes_of(r).contains(QStringLiteral("已锚定（缓存复核）")),
                  "anchor cache: status never shows unanchored cache as anchored");
        }

        // 旧缓存(无标记):兼容可用,一律按未锚定,即使本轮清单已发布
        {
            const QString old_cache = tmp.filePath("anchor-old-cache");
            QDir().mkpath(old_cache);
            check(write_json(old_cache + "/official.json",
                             QJsonObject{{"format", 1},
                                         {"fetched_at", double(QDateTime::currentSecsSinceEpoch())},
                                         {"source", kOfficialUrl},
                                         {"mirror_prefix", mirror},
                                         {"feed", QJsonDocument::fromJson(official_feed).object()}}) &&
                      write_json(old_cache + "/topic.json",
                                 QJsonObject{{"format", 1},
                                             {"fetched_at", double(QDateTime::currentSecsSinceEpoch())},
                                             {"topic", "bplc-plugin"},
                                             {"via", "catalog"},
                                             {"repos", QJsonArray{QJsonObject{
                                                  {"owner", "alice"}, {"name", "a"},
                                                  {"default_branch", "main"}, {"stars", 2},
                                                  {"feed", QJsonDocument::fromJson(feed_bytes(
                                                                QJsonArray{plugin_obj(
                                                                    "comm-old",
                                                                    QJsonArray{version_obj("1.0.0")})}))
                                                               .object()}}}}}),
                  "anchor old cache: write pre-mark caches");
            FakeNet down;
            down.routes[kAnchor] = ok_body(manifest2(feed_sha, cat_sha));
            FakeNet off_down;
            off_down.routes[kOfficialUrl] = fail("connection refused");
            MarketLoader l;
            make_loader(l);
            l.fetcher = down.fn();
            l.official_fetcher = off_down.fn();
            l.cache_dir_override = old_cache;
            check(run_load(l, true, &r) && r.official_tier == MarketTier::Cache &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      r.topic_source == MarketTopicSource::Cache &&
                      !r.topic_cache_anchored &&
                      find(r.plugins, "comm-old") != nullptr,
                  "anchor old cache: unmarked caches usable but unanchored");
            check(notes_of(r).contains(QStringLiteral("官方列表来自旧缓存（无校验标记），未锚定校验")) &&
                      notes_of(r).contains(QStringLiteral("社区插件来自旧缓存（无校验标记），未锚定校验")),
                  "anchor old cache: status names missing mark per side");
        }
    }

    // ---------------- 17b. 锚定通过但解析失败:不沿用已锚定结论 ----------------
    {
        const QString kAnchor = market_discovery::anchor_url();
        const QByteArray garbage = QByteArrayLiteral("{\"not\":\"a feed\"}");
        const QString garbage_sha = market_discovery::sha256_hex(garbage);
        auto manifest3 = [](const QJsonValue& fsha, const QJsonValue& csha) {
            return QJsonDocument(QJsonObject{
                {"version", 1},
                {"feed", QJsonObject{{"url", kOfficialUrl}, {"sha256", fsha}}},
                {"community",
                 QJsonObject{{"url", market_discovery::default_catalog_url()},
                             {"sha256", csha}}}})
                .toJson();
        };
        // feed 字节对上清单但不是合法 feed -> 回落内置副本,不得显示已锚定
        {
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest3(garbage_sha, QJsonValue::Null));
            anet.routes[market_discovery::search_url("bplc-plugin")] =
                ok_body(search_bytes(QJsonArray{repo_item("r2", "p")}));
            anet.routes[repo_raw("r2", "p")] = net.routes.value(repo_raw("r2", "p"));
            FakeNet off_garbage;
            off_garbage.routes[kOfficialUrl] = ok_body(garbage, mirror);
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.official_fetcher = off_garbage.fn();
            l.cache_dir_override = tmp.filePath("anchor-garbage-feed-cache");
            check(run_load(l, true, &r) && r.official_tier == MarketTier::Embedded &&
                      r.official_anchor == MarketAnchorState::Unanchored &&
                      !market_discovery::anchor_status_notes(r)
                           .join(QStringLiteral(" · "))
                           .contains(QStringLiteral("官方列表校验已锚定")),
                  "anchor parse-fail: verified-but-invalid feed falls back unanchored");
        }
        // 目录字节对上清单但解析失败 -> 回落实时搜索,不得沿用目录已锚定
        {
            const QString feed_sha = market_discovery::sha256_hex(official_feed);
            FakeNet anet;
            anet.routes[kAnchor] = ok_body(manifest3(feed_sha, garbage_sha));
            anet.routes[mirror + kCat] = ok_body(garbage);
            anet.routes[market_discovery::search_url("bplc-plugin")] =
                ok_body(search_bytes(QJsonArray{repo_item("r2", "p")}));
            anet.routes[repo_raw("r2", "p")] = net.routes.value(repo_raw("r2", "p"));
            MarketLoader l;
            make_loader(l);
            l.fetcher = anet.fn();
            l.cache_dir_override = tmp.filePath("anchor-garbage-cat-cache");
            check(run_load(l, true, &r) && r.topic_source == MarketTopicSource::Live &&
                      r.catalog_anchor == MarketAnchorState::Unanchored &&
                      market_discovery::anchor_status_notes(r)
                          .join(QStringLiteral(" · "))
                          .contains(QStringLiteral("社区插件来自实时搜索，未经官方校验锚定")),
                  "anchor parse-fail: verified-but-invalid catalog falls back to live unanchored");
        }
    }

    if (g_fails == 0)
        std::printf("\nRESULT: ALL PASS (%d checks)\n", g_checks);
    else
        std::printf("\nRESULT: FAILURES (%d of %d checks failed)\n", g_fails, g_checks);
    return g_fails == 0 ? 0 : 1;
}
