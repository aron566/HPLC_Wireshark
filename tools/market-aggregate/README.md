# market-aggregate — 社区插件聚合目录（community.json）

插件市场客户端（`src/plugin/market/market_discovery.*`）读社区插件时，**先读聚合目录**：

```
https://raw.githubusercontent.com/aron566/BPLC_Plugin_Market/dist/community.json
```

目录不可用（不存在、`version`≠1、topic 不符、`generated` 早于 48 h、为空、校验后无有效仓库）
才回落到实时 GitHub topic 搜索，再回落到磁盘缓存。设计参照 yetone/magpie 的插件目录
（工作流定时聚合 → dist 分支 → 客户端先读目录、失败才实时搜索）。

> **这些文件要装到官方市场仓库 `aron566/BPLC_Plugin_Market` 才会生效。**
> 放在 HPLC_Wireshark 的 `tools/` 下 GitHub 不会运行它们；这里只是待安装的副本
> （本次无法从 Eric5666 账号 fork 市场仓库提 PR，故先随 PR #39 提交）。

## 安装（维护者，在 BPLC_Plugin_Market 仓库）

| 本目录文件 | 放到市场仓库 |
|---|---|
| `aggregate_community.py` | 仓库根目录 `aggregate_community.py`（与 `update_market_json.py` 同级） |
| `community-aggregate.yml` | `.github/workflows/community-aggregate.yml` |
| `test_aggregate_community.py` | 可选：仓库根目录，离线自测 |

1. 复制上面两个（或三个）文件，提交到 `main`。
2. 仓库 *Settings → Actions → General → Workflow permissions* 允许 *Read and write*
   （工作流已声明 `permissions: contents: write`，组织/仓库默认只读时需打开）。
3. *Actions → community-aggregate → Run workflow* 手动跑一次；之后每 30 分钟自动跑。
   首次运行会创建 `dist` 分支（单个 orphan commit，强推覆盖，不累积历史）。

不需要额外 secret：搜索用工作流自带的 `GITHUB_TOKEN`（认证后 30 次/分钟），
raw `market.json` 匿名读取。

## 工作流做什么

1. GitHub 搜索 `topic:bplc-plugin archived:false fork:false`，按 stars 降序，分页（每页 100，最多 10 页）；
   跳过归档/禁用/fork 仓库和官方 owner（`aron566`）名下的仓库；owner / 仓库名 / 默认分支按客户端同一白名单校验。
   限流（429，或 403 + `x-ratelimit-remaining: 0` / 正文含 rate limit）时按 `Retry-After` / `x-ratelimit-reset`
   等一次（≤ 120 s），再限流则本轮失败、`dist` 保持原样。
2. 取 stars 最多的 50 个仓库，读
   `https://raw.githubusercontent.com/<owner>/<repo>/<default_branch>/market.json`（≤ 1 MiB）。
   只解析 JSON，不运行这些仓库的任何代码。
3. 条目规则与客户端 `parse_unofficial` 一致：名称须过 `plugin_name_is_safe`
   （`[A-Za-z0-9][A-Za-z0-9._-]{0,63}`）；版本只留 64 位十六进制 `sha256` + `https` 包地址的；
   无可用版本的插件不收；非 https 的 `readme_url` 删除；`min_app_version` / `min_api_version` /
   `min_wire_version` / `platforms` / `abi` 等字段原样保留。客户端读目录后仍逐条复核一遍。
4. 写 `community.json`：

   ```json
   {
     "version": 1,
     "generated": "2026-12-24T02:00:00Z",
     "topic": "bplc-plugin",
     "plugins": [{
       "repo": "owner/name", "owner": "owner", "default_branch": "main",
       "stars": 3, "pushed": "2026-12-20T08:00:00Z",
       "source": "https://raw.githubusercontent.com/owner/name/main/market.json",
       "entries": [ /* 该仓库 market.json 的 plugins（已过滤） */ ]
     }]
   }
   ```

   插件列表没变且上次 `generated` 不足 24 h 时不推送（避免每 30 分钟一个提交）；
   超过 24 h 即使没变也重推一次，保证客户端看到的 `generated` 始终在 48 h 有效期内。

## 镜像规则

社区实时发现与包下载一律直连原地址，不走镜像。
`community.json` 在官方仓库里，与官方 feed 同走镜像回落：走镜像是
中国大陆无法直连时才走的回落（客户端按官方 feed 选中的镜像前缀拉取），
不是默认信任扩大。官方校验锚定（Magpie 式）：客户端加载前直连官方
校验服务器取清单（永不走镜像），官方 feed 与 `community.json` 的下载
字节 SHA-256 须等于清单值（清单地址须与实际请求文件一致）；社区包
sha256 在目录内，仅当目录锚定成功时信任链才闭合。对不上硬失败：拒用
该文件并报错点名期望/实际/来源，不回落镜像自带校验和/缓存/实时搜索。
服务器不可达、清单未发布（sha256 为 null）或地址不一致时，该文件回落
现状并明示未锚定，不得显示为已验证；状态行分别标明官方列表与社区
来源的锚定状态。自定义聚合目录（`BPLC_MARKET_CATALOG` 前插）、实时
搜索、未锚定缓存与本会话结果不经官方锚定，如实标注（自定义目录不
误报校验服务不可达）。目录缓存保存原始字节、其 SHA-256 与下载时锚定
状态，回落时复核通过才可显示已锚定，无标记旧缓存一律按未锚定。
风险明示：未锚定时镜像被攻破可整表改写目录（社区包地址+sha256、
repo/source/author），与官方 feed 同级；此接受仅限官方仓库文件，
不扩到社区来源。

## 本地自测

```
python3 tools/market-aggregate/test_aggregate_community.py      # 离线，假 HTTP
GITHUB_TOKEN=... python3 tools/market-aggregate/aggregate_community.py --out /tmp/community.json
```

客户端侧可用 `BPLC_MARKET_CATALOG=file:///tmp/community.json`（调试构建或 `BPLC_ALLOW_FILE_FEED=1`）
前插一个本地目录试读；`BPLC_MARKET_CATALOG=off` 强制只走实时搜索。
