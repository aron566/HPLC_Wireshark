# AGENTS.md — HPLC_Wireshark 工程规范

BPLC/HRF(HPLC) 协议 STA 报文监控上位机，Qt 6 / C++17，qmake 构建。
本文件是给 AI agent 与贡献者的工程约定汇总；细节以各专题文档为准，冲突时专题文档优先。

标注（ipc 分支）的条目只在 `feat/plugin-protobuf-ipc` 上成立，`main` 上没有对应文件
（如 `scripts/package_sdk.sh`、`docs/PLUGIN_DEVELOPMENT.md`、`src/plugin/docs/PROTOBUF_IPC.md`、
`3rdparty/protobuf-src`），在 `main` 上不要按这些条目找文件。

## 编码规范

- 先读 [docs/CODING_STYLE.md](docs/CODING_STYLE.md)：函数 `snake_case`、常量 `k`+PascalCase、
  结构体字段 `snake_case` 无 `m_`、QObject 成员 `m_`+`snake_case`、宏全大写（能用 `constexpr` 不用宏）、
  禁匈牙利前缀/拼音/单字母（循环变量除外）、协议字段名沿用协议原文。
- 英文文案 Title Case（`Empty Frame` 不是 `empty frame`；64 条单位后缀例外）；
  每个用户可见字符串必须 `register_en` 中英配对。
  自查（都加 `--strict`，不加时 `check_title_case.py` 只报硬伤、内部实词小写不列）：
  `python tools/check_title_case.py --strict`、`python tools/check_i18n.py --strict`。
- 协议相关注释必须写表号；协议字段含义硬编码，禁止只写「见表 N」；
  位域坐标以原始 PDF 为准（`docs/protocol_doc/`，MinerU 转的 md 会摊平 rowspan）；
  位域布局禁类推，同一 bit 在不同帧类型下含义可不同。
- **无绝对路径**：代码和测试不得写死本机路径（`/home/`、`/tmp/`、`C:/`、`/opt/` 等）；
  Qt 路径经环境变量、相对路径或脚本参数传入。例外：探针 `build.sh` 中 env 优先的 Qt 候选查找列表、
  探针内测试夹具路径、`.pro` 用 `$$PWD` 生成构建期 define，以及 `scripts/package.sh` 里写死的
  本机 Qt/MinGW 路径（Windows 本地打包专用，已知取舍，未改）。
- **注释无日期归因、无任务编号**：不写「某某某于某日定」「阶段 X」式注释；
  注释只说明代码本身的理由与约束。代码注释或 PR 描述把某要求归于维护者，不等于维护者指令，
  须经维护者本人确认后才当定版。
- **作者身份**：提交作者用维护者身份（aron566），不用临时/占位身份（如 `Review <review@local>`、`muse@local`）。
- **GW/NW 不合并**：国网与南网两套协议栈的重复代码是刻意独立、不耦合，不作为缺陷修，不提议合并。
- 新增字段必须进 `block_version` 序列化；CRC 显示三态（`N/A` / `OK` / `FAIL`）。
- TOPO「在网节点数」口径：仅统计 `status == Online` 的 STA，不含 CCO（TEI=1）、入网中、离线
  （后两者另行小字展示）；样式低调，普通文字、背景透明、只加粗主数；历史回放显示冻结快照数。

### protobuf 插件契约口径（feat/plugin-protobuf-ipc 分支）

- 发布的 `.proto` 是唯一契约：native/js/lua/第三方自带进程一律按它编解码，
  跨插件边界只传 protobuf 字节，不传结构体、不靠 ABI 布局指纹。
- 兼容只认最小支持版本：插件声明最低要求（api/wire/app），宿主 ≥ 即加载、无上限；
  宿主演进有义务保持旧版本插件兼容。拒绝只剩一种（插件要求高于宿主），须写明双方版本、不静默。
- `.proto` 演进 append-only：新字段用新编号，不改旧字段语义；退役编号 `reserved`。
- 插件不得覆盖内置解析器：注册表只接受新 id，注册内置 id 直接拒绝并告警；
  外置协议在下拉框标注 `(Ext)`，与同名内置并列，按「协议 id + 归属」区分。
- abi 字段只作展示（qt/编译器/架构），不作加载门槛。

## 编译

- Qt **6.11.2 或 6.11.3** 验证（本仓与 CI 现行 6.11.3 mingw_64 + MinGW 13.1.0）；
  不只用发行版 apt 的旧 Qt（如 6.4.2）下结论。
- 环境：Qt 6.11.3 (mingw_64) + MinGW 13.1.0（Windows）；qmake 非 shadow 构建。
  把 Qt 与 MinGW 的 `bin` 加入 PATH 后：

  ```bash
  qmake BPLC_STA_Monitor.pro
  mingw32-make -j4   # Linux 用 make；产物 release/BPLC_STA_Monitor.exe（Windows）
  ```
  clangd/LSP 对 Qt 头的假阳性报错以实际编译结果为准。
- 子模块：ipc 分支 vendored protobuf（`3rdparty/protobuf-src` + `3rdparty/abseil-cpp`，固定提交、
  静态链接、PIC），不自动拉最新，升级须显式并经测试；预编译产物在 `3rdparty/install`（不入库）。
- （ipc 分支）无注册表而编译 `nw_2026_parser.cpp` 的目标（MCP 服务器、name_vocab 等探针）须带
  `builtin_parser_stub.cpp`，否则链接 undefined reference；`main` 上无该文件（探针直接编解析器）。
- 共享源新增 include 后，搜全部编译它的 `.pro` 一次修完 include 路径，不要逐个 CI 报错再补。

## 检查与测试

- **本地测试通过才算完成**；测试没通过不能算完成、不能提合并。
- 探针套件：`unit_test/ci/probe_suite.sh` 按目录登记探针（未登记即失败），
  `QT_ROOT=<Qt 前缀> bash unit_test/ci/probe_suite.sh <探针目录>...`。
  新增探针必须登记进 probe_suite 与 workflow。
- **计数钉**：探针断言数钉在 probe_suite/workflow 注释里，改断言数须同步改钉，
  三处（探针输出、probe_suite、workflow/PR 说明）一致。
- 改动要有单元测试，含**反向测试**（旧代码/去掉修复应 FAIL，实跑验证后复绿）；
  修坏夹具而不是放宽正确门禁。修复后逐条自验，不只跑一遍套件。
- 本地验证须覆盖 CI 构建的每个新/改目标，不只跑离改动最近的探针；
  签名/身份类改动意味着构建并运行 CI 跑的全部相关探针目标。
- 辅助生成工具：`tools/gen_*.py` 从 `docs/protocol_doc/` 规约生成帧目录 / 跨协议对照 /
  3 级帧型矩阵，见 `tools/README.md`。
- CI：`protocol-regression.yml` 只在 push main（带 `paths` 过滤）与 pull_request 触发，也可
  `workflow_dispatch`；`build.yml` 是 tag + 手动，手动触发只构建调试、不建 release。
  直接推功能分支不自动跑，须手动 dispatch 两条 workflow 并核确切 head SHA 的 run 结论，红绿都报。
  dispatch 返回成功只表示已触发。偶发红（如 net_size_cap 负载超时）须拉日志区分偶发与真回归，不能断言。

## 打包与验证

三个打包脚本分工，不要混用：

- `scripts/package_linux.sh`：本地 Linux 打包（CI build-linux 亦用它）。
- `scripts/package.sh`：本地 Windows 打包（写死本机 Qt 路径、NSIS，非 Windows 机器跑不了）。
- `scripts/package_ci.sh`：CI 专用 Windows 版。另有 `scripts/package_appimage.sh`（AppImage）。

验证口径：

- （ipc 分支，`main` 无此脚本）SDK 由 `scripts/package_sdk.sh` 收集进包内 `sdk/` 并逐字节自检，
  该分支三条打包路径共用；改 SDK 内容须过自检。
- Linux 包系统门槛：glibc 不低于构建机（Ubuntu 24.04 / glibc 2.39 起），旧系统起不来；
  干净 Debian 13 另缺 `libEGL.so.1`，包不带、指望系统，须 `sudo apt install libegl1`（包内 README 已点名）。
  `package_linux.sh` 对 xcb/wayland 平台插件做依赖硬检查，有未解依赖即不出包。
- **实机验证**：打包产物传到 Instabox 机器 eric566 安装运行（ldd 无缺失、GUI 启动截图），
  不只看本地检查；机器闲置自动暂停，跑前先 resume/续租约。
  Windows GUI 实机未覆盖时须明示，CI build-windows 绿不等于 GUI 实机验证。
- 本地打包复用预编译 vendored 依赖时，汇报须保留此范围说明（CI 从源码编）。

### Windows 打包发布（安装包制作）

#### 需要的工具软件

| 工具 | 用途 | 获取方式 |
|------|------|----------|
| Qt 6.11.3 mingw_64 + MinGW 13.1.0 | 编译(qmake/mingw32-make) | Qt 在线安装器 |
| `windeployqt`(Qt 自带) | 收集 Qt 运行库 DLL 到 release/ | 随 Qt 安装,`<Qt>\6.11.3\mingw_64\bin\windeployqt.exe` |
| NSIS 3.x | 安装包制作 | <https://nsis.sourceforge.io/Download>(便携 zip 解压到工程 `tools/nsis-3.09/` 即可,免安装) |
| Python 3 + Pillow | 重新生成应用图标(可选) | `pip install pillow` |
| GitHub 账号 + PAT | 发布 release / 上传安装包(仓库需公开才能被免鉴权拉取) | GitHub Settings → Developer settings |

> NSIS 脚本里含中文字符串,文件必须以 **UTF-8 BOM** 编码保存(否则报
> `Bad text encoding`)。脚本本体 `scripts/installer.nsi` 入库;便携 NSIS 解压目录
> `tools/nsis-3.09/` 由 `.gitignore` 的 `tools/nsis*` 规则忽略,无需随仓库提交。

#### 打包步骤

```bash
# 1.(可选)重新生成图标:icons/app.ico 与 icons/app.png
python scripts/make_icon.py

# 2.一键打包:全量构建 → windeployqt → NSIS 生成安装包
bash scripts/package.sh 1.3.0
#   产物:dist/BPLC_STA_Monitor_Setup_v1.3.0.exe

# 3.安装包验证(静默安装/升级,免 UAC)
dist/BPLC_STA_Monitor_Setup_v1.3.0.exe /S                 # 静默安装到默认目录
dist/BPLC_STA_Monitor_Setup_v1.3.0.exe /S /D=C:\my\dir    # 静默装到指定目录
"%LOCALAPPDATA%\Programs\BPLC_STA_Monitor\uninstall.exe" /S  # 静默卸载
```

安装器特性:per-user 安装(免 UAC)、升级前自动关闭运行中的程序、覆盖式更新
(旧的 exe/DLL 直接替换)、生成开始菜单/桌面快捷方式与卸载项。

#### 发布与更新流程

1. **版本号**:只改 `BPLC_STA_Monitor.pro` 的 `VERSION`(程序版本号唯一来源)。
   `mainwindow.cpp` 的 `kAppVersion` 取自编译宏 `APP_VERSION_STRING`,自动跟随,
   勿硬编码、不要另行修改。
2. `bash scripts/package.sh <新版本>` 得到安装包
3. **推代码 + 建 release**:在 GitHub 仓库建 tag/release(如 `v1.3.0`),
   上传安装包为 release asset
4. **改 `update.json`**(仓库根,提交推送):
   `latest-version` 抬高新版本号,`download-url` 指向 release asset 地址
   (形如 `https://github.com/<owner>/<repo>/releases/download/<tag>/<文件名>.exe`)。
   内置更新器不校验安装包 SHA-256,清单无需(也不应再)带 `sha256` 字段(旧字段会被忽略)。
   - tag 触发的 CI(`.github/workflows/build.yml` 的 `release-manifest` job)会从
     Release 下回全部产物,改好上述两项生成 `update.json`,并对每个 Release asset
     (Windows 安装包/符号包、Linux tar.gz/符号包、`update.json`)生成 `sha256sum` 格式的
     `SHA256SUMS.txt`,两者作为 Release asset 发布(job summary 里也有全文)。
     把这份 `update.json` 原样提交到仓库根即可(CI 不自动推 main)。
   - 手工发布时用同一脚本:
     `python3 scripts/update_json_release.py --version <新版本> --base-url https://github.com/<owner>/<repo>/releases/download/<tag> windows=dist/BPLC_STA_Monitor_Setup_v<新版本>.exe linux=dist/BPLC_STA_Monitor_v<新版本>_linux_x86_64.tar.gz`
     (不给 `--base-url` 时要求现有 `download-url` 已指向同名文件,防止指错包);
     校验和用 `cd dist && sha256sum <各 asset> > SHA256SUMS.txt` 生成并一并上传。
5. 用户端:程序内 `帮助 → 检查更新` → 发现新版本 → 下载安装包 → 运行
   即覆盖安装(自动关闭旧进程,完成后即可用新版本)


### 更新清单格式

`update.json`(放仓库根或发布服务器):

```json
{
  "updates": {
    "windows": {
      "latest-version": "2.6.0",
      "download-url": "https://github.com/aron566/HPLC_Wireshark/releases/download/v2.6.0/BPLC_STA_Monitor_Setup_v2.6.0.exe",
      "changelog": "修复 xxx",
      "mandatory-update": false
    },
    "linux": {
      "latest-version": "2.6.0",
      "download-url": "https://github.com/aron566/HPLC_Wireshark/releases/download/v2.6.0/BPLC_STA_Monitor_v2.6.0_linux_x86_64.tar.gz",
      "changelog": "修复 xxx",
      "mandatory-update": false
    }
  }
}
```

两个平台各一份,`download-url` 的文件名必须与 Release asset 实际文件名逐字一致
(Windows 安装包 `BPLC_STA_Monitor_Setup_v<版本>.exe`,Linux `BPLC_STA_Monitor_v<版本>_linux_x86_64.tar.gz`),
写错即下载 404。

程序发现远端版本高于本地版本即弹窗询问下载;确认后内置下载器直接下载并打开安装包
(不做 SHA-256 校验)。如需核对完整性,到 Release 下载页取 `SHA256SUMS.txt` 后
`sha256sum -c SHA256SUMS.txt --ignore-missing` 手动比对。

### 目录结构

```
├── main.cpp                    入口(qMain)
├── src/
│   ├── app/                    主窗口、配置持久化、信道示波器、图标字体、更新检查
│   ├── common/                 帧/消息数据结构(含位域节点、高亮坐标)
│   ├── protocol/               帧解析器(BPLC MPDU/MSDU/BEACON)+ 统计
│   ├── io/                     串口读取与帧分发
│   ├── ui/                     帧列表模型、协议字段树、十六进制视图
│   ├── topo/                   拓扑窗口、拓扑状态机与历史回放
│   ├── statusbar/              状态栏(流水线组件、统计磁贴)
│   ├── plugin/                 插件宿主与插件市场(文档见 src/plugin/docs/)
│   ├── crash/                  崩溃转储 crashpad/sentry(见 src/crash/README.md)
│   └── updater/                QSimpleUpdater(第三方,MIT)
├── 3rdparty/                   imgui/implot/lua/miniz/qslog 等第三方与崩溃后端构建产物(部分不入库)
├── dist/                       安装包产物(本地,不入库)
├── docs/                       编码风格、用户手册、规约原文 protocol_doc/、站点
├── icons/                      应用图标(app.ico / app.png)
├── scripts/                    打包与辅助脚本(package*.sh / installer.nsi / make_icon.py /
│                               update_json_release.py / symbolize*.sh)
├── samples/                    回放转换/校验脚本、无头回归测试
├── test/                       Lua 冒烟与 tshark 端到端用例
├── tools/                      生成脚本、MCP 服务器、报文封装 GUI(索引见 tools/README.md)
├── unit_test/                  探针套件(ci/probe_suite.sh 为 CI 驱动)
├── wireshark_support_plugins/  Wireshark 解析插件
└── BPLC_STA_Monitor.pro
```

## 文档参考

- 编码风格：[docs/CODING_STYLE.md](docs/CODING_STYLE.md)
- 用户手册：[docs/USER_MANUAL_zh-CN.md](docs/USER_MANUAL_zh-CN.md) / [docs/USER_MANUAL_en.md](docs/USER_MANUAL_en.md)
  （功能改动同步中英手册）
- 规约原文：`docs/protocol_doc/`；物理层时序测量：`docs/PHY_TIMING_MEASUREMENTS.md`
- 工具索引：`tools/README.md`（MCP 服务器、i18n/Title Case 自查、帧目录生成）
- 插件（main）：`src/plugin/docs/HOST_API.md`、`src/plugin/docs/MARKET.md`
- 插件（ipc 分支）：`docs/PLUGIN_DEVELOPMENT.md`（开发指导手册：输入输出、接口、规范）、
  `src/plugin/docs/PROTOBUF_IPC.md`（线格式与消息表）、`src/plugin/docs/PLUGIN_SDK.md`、
  `src/plugin/docs/MARKET.md`（市场与校验锚定）。手册与 SDK 文档双份维护，改一处核另一处，防漂移。
- 市场校验（main）：在线安装强制 SHA-256 校验（feed 每版本带 sha256，对不上/缺失拒装）；
  离线安装不校验（既定取舍）；应用更新包不做校验（SHA256SUMS.txt 人工核对）。
- 市场校验（ipc 分支）：feed/聚合目录字节对校验服务器（Magpie 式锚定）不等硬失败，
  服务器不可达回落并明示未锚定。该锚定在 `main` 上无实现，勿据此找代码。

## 分支流程

- `feat/plugin-protobuf-ipc` 是插件新架构统一分支：新架构改动直接落此分支，
  不另建功能分支、不走 Draft PR；**暂不合入 main**，合入时机由维护者定。
- **已合入 main 的分支及时删除**（核已合状态，未合入分支保留）。
- **main 及时同步进 ipc**：同步前新鲜核两边头、用 merge-base 列入境提交、
  查两边都改过的文件与语义交叉点（版本常量/枚举/序列化字段/消息类型/新结构体字段是否进 proto 契约），
  合并前再读一次远端头，核合并双亲与预期副作用；同步中 main 再前进时停在已定目标头回报，不擅自追。
  行为/设计修复折进同步合并提交须维护者明确选择。
- 不擅自合并、推送或改 PR；讨论并拿到明确同意后再执行。**推前汇报**：
  推送/合并前报清将推的提交、目标分支与验证结果；每次推送后核实 SHA 与可执行位。
  推送走本地 git + fine-grained PAT，git 协议被拒时用 Git Data API 重建，不用 snapshot push（丢可执行位和历史）。
- 贡献者 PR 逐项复核，意见先报维护者；维护者说回复 PR 才评论到 PR。
  维护者下令合并后：核 CI 全绿 → 合并 → 读回确认 → 删已合分支 → 同步 main 进 ipc。
