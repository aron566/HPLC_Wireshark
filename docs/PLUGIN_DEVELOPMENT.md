# BPLC STA Monitor 插件开发指导手册

> 适用范围：新插件框架（统一 protobuf 架构，宿主 api=1、wire=11）。
> 本手册是插件作者的**规范入口**：说明每种插件的输入、输出、接口、
> 生命周期与必须遵守的规范。字段级定义以发布的 `plugin_wire.proto`
> 注释为唯一契约；本手册与 `.proto` 冲突时以 `.proto` 为准。

配套文档（发行包 `sdk/docs/` 内，仓内在 `src/plugin/docs/`）：

| 文档 | 定位 |
|---|---|
| 本手册 `PLUGIN_DEVELOPMENT.md` | 规范总览：选型、输入输出、义务清单、发布流程 |
| `PLUGIN_SDK.md` | 从零上手流程与独立构建命令 |
| `PROTOBUF_IPC.md` | 线格式、消息表、兼容与 TOPO/导入导出流程口径 |
| `HOST_API.md` | 脚本 `host.*` API 与脚本对象形状（英文契约） |
| `MARKET.md` | 市场 feed、社区发现、安装链、沙箱（英文） |
| `plugin_wire.proto` | **唯一字段契约**（发行包 `sdk/plugin_wire.proto`） |

仓内对应位置：`src/plugin/ipc/plugin_wire.proto`、
`src/plugin/plugin_api/`（native 头）、`src/plugin/examples/`（9 示例）。

---

## 1. 总原则（先读这一节）

1. **唯一契约**：跨插件边界只传 `plugin_wire.proto` 定义的 protobuf
   字节（脚本侧由宿主桥成对象）。不传 C++ 结构体、不传 Qt 类型、
   不依赖宿主内部头文件。宿主内部结构如何实现与插件无关。
2. **最小支持版本**：插件只声明要求的**最低**宿主版本
   （`api_version` / `min_wire_version` / `min_app_version`），
   宿主版本 ≥ 声明值即加载，**无上限**；宿主演进有义务保持旧插件
   可用。不要写版本区间、不要按版本号猜功能（见 §11）。
3. **能力靠声明**：解析器、feed 订阅、自带窗口、图形面板都必须在
   清单 `plugin.json` 里显式声明；未声明的能力宿主不会调用，
   声明了却无实现会明确加载失败，不静默降级（图形除外口径见 §8）。
4. **拒帧 ≠ 报错**：正常拒帧用 `accept=false` 表达；返回错误/
   抛异常/超时/非法 protobuf 是插件故障，可能停用插件并停止采集
   （见 §7.4）。
5. **填什么显示什么**：外置解析器的结果直接进列表、TOPO、feed 与
   导出，宿主不另跑内置解析补字段。哨兵值、拓扑事件、原始字节
   回填都是作者义务（见 §6）。
6. **不能覆盖内置**：插件只能注册新协议 id；注册内置 id 被拒绝。
   同名内置与外置协议在下拉框并列，外置标 `(Ext)`（见 §7.1）。
7. **身份是 `name`，`protocol_id` 可选**：纯分析/面板插件可不填
   `protocol_id`，以 `name` 独立身份加载、只订阅 feed，不注册
   解析器、不进下拉框；同 `protocol_id` 不同 `name` 可共存，
   解析器注册归属唯一（§3、§7.1）。
8. **脚本解析器必须自带窗口**：js/lua 声明 `has_parser` 必须同时
   声明 `provides_windows`，自带界面/字段树/hex——宿主字段树
   不渲染脚本 `parse` 返回的 `fields`；未声明加载时明确告警
   （§7.2）。native 解析器可走宿主渲染。

## 2. 插件类型选型

| 你想做 | runtime 建议 | 清单声明 | 入口 | 示例 |
|---|---|---|---|---|
| 新协议解析器（宿主界面渲染） | native | `has_parser` | `parse` | `echo_parser` |
| 新协议解析器（自带窗口） | native/js/lua | `has_parser`+`provides_windows`（脚本解析器**必须**自带窗口，§7.2） | `parse`+激活通知 | §7.2（无现成示例） |
| 二次分析（帧周期、覆盖率等） | 任意 | `subscribe_msdu_info`（`protocol_id` 可不填） | `on_msdu_info` | §6.4（示例未声明，照加） |
| 图形/拓扑面板 | native/js/lua | `graphics`（+`panel`） | `render_png`/`render(p)` | `cpp_coverage`、`js_graphics`、`lua_graphics`、`js_topo` |
| 文本诊断/报表面板 | js/lua | `panel`（+`panel_function`） | 脚本函数 | `lua_diag`、`lua_report` |
| 插件间协作 | 任意 | 无（总线按名寻址） | 总线入口 | §9 |

三种 runtime 对比：

| runtime | 入口文件 | 你写什么 | 依赖 | 隔离 |
|---|---|---|---|---|
| `native` | 动态库 `.so`/`.dll` | C++17，导出工厂符号，protobuf 字节进出 | `plugin_api` 头 + 自生成 proto 代码 + protobuf 运行库 | 独立 host 进程；代码完全受信，无沙箱 |
| `js` | `.js` | 全局函数 `get_info()`/`parse(frame)` 等 | 无（宿主 QJSEngine） | 独立 host 进程；每调用 3 秒预算 |
| `lua` | `.lua` | 同上（Lua 形状） | 无（宿主沙箱 Lua） | 独立 host 进程；受限标准库，每调用 2 亿指令预算 |

**进程模型**：每个插件由主程序拉起一个独立的 `bplc-plugin-host`
进程加载，插件崩溃不带崩主程序；主程序与 host 之间走本机 socket +
4 字节大端长度前缀的 protobuf `Envelope`。**没有「自带可执行文件」
runtime**：第三方进程不能直接接 socket，插件必须以 native 库或
js/lua 脚本形态被 host 加载；Hello/ParseRequest 等线消息由 host
按清单与接口代发代收，作者不实现 socket 帧。理解线格式（§5）的
意义是理解能力位、超时与停用语义。

## 3. 插件包与清单 plugin.json

插件包 = 一个目录（开发期）或 zip（发布，根目录直接放文件、
不多套一层）：

```
plugin.json     # 清单（必填）
<entry>         # 入口：native 库 / .js / .lua
README.md       # 可选；市场详情优先展示包内 README
...             # 资源文件（脚本 require 限插件目录内）
```

最小解析器清单：

```json
{
  "name": "my-proto",
  "version": "1.0.0",
  "runtime": "native",
  "entry": "my_proto",
  "api_version": 1,
  "min_wire_version": 11,
  "min_app_version": "2.4.3",
  "protocol_id": "MYPROTO_2024",
  "display_name": "我的协议",
  "display_name_en": "My Protocol",
  "description": "...",
  "author": "...",
  "has_parser": true
}
```

字段规范（必填缺失/形态非法 = 清单无效、插件不加载，原因在插件
列表状态串可见）：

| 字段 | 必填 | 规范 |
|---|---|---|
| `name` | 是 | 唯一标识，匹配 `[A-Za-z0-9][A-Za-z0-9._-]{0,63}`；总线按此名寻址；同名后加载者胜；安装目录 `plugins/<name>/` |
| `version` | 是 | 语义化版本字符串 |
| `runtime` | 是 | `native` / `js` / `lua` |
| `entry` | 是 | 相对插件目录、不得越出。native 可填裸库名（`my_proto` → Unix `libmy_proto.so` / Windows `my_proto.dll`，一个 zip 放双平台二进制靠这个）或显式文件名；脚本填确切文件名 |
| `api_version` | 是 | 要求的**最低**宿主 api（当前 1）；≤0 无效 |
| `min_wire_version` | 否 | 要求的最低宿主 wire（整数，当前 11）；缺省不声明 |
| `min_app_version` | 否 | 要求的最低主程序版本（点分数字串）；与市场 feed 同名字段同语义 |
| `protocol_id` | 否 | 协议标识（如 `MYPROTO_2024`）。**可选**：纯分析/面板插件可不填，以 `name` 为独立身份加载、只订阅 feed，不注册解析器、不进下拉框；声明 `has_parser` 时必填（无从注册则清单无效）。同 `protocol_id` 不同 `name` 可共存，注册归属唯一先到先得。旧清单填了照常接受 |
| `display_name`/`display_name_en` | 否 | 显示名；英文缺省回退中文 |
| `description`/`description_en`/`author` | 否 | 市场与详情展示（社区插件 author 以仓库 owner 为准，见 §10） |
| `has_parser` | 否 | 能力位 bit0：注册外置解析器进下拉框 `(Ext)`。缺省 false |
| `subscribe_msdu_info` | 否 | 能力位 bit1：订阅 MsduInfo feed（§6.4）。缺省 false |
| `provides_windows` | 否 | 能力位 bit2：自带窗口（§7.2）。缺省 false；**js/lua 解析器必须声明**（脚本解析器自带界面/字段树/hex，未声明加载告警） |
| `graphics` | 否 | 提供图形面板；声明了但后端无图形实现则加载明确失败 |
| `panel` | 否 | 面板类型：`topo`/`replay`/`diag`/`report`/`stats` |
| `panel_function` | 否 | 文本类面板调用的脚本函数名 |
| `settings` | 否 | 可配置项数组；市场对话框生成设置表单，脚本 `host.getSetting` 读；形状见 `MARKET.md` Plugin settings |
| `abi` | 否 | native 展示标识（`qt<大版本>-<编译器>-<架构>`，可按平台写对象）；**不作加载门槛**，缺失/不符都不拒绝；脚本不需要 |

版本声明规范：三者都是「最低要求」，宿主 ≥ 声明即加载/安装、
无上限；声明高于宿主才拒绝，拒绝文案写明双方版本；写了但形态
非法（负数/非整数/非点分数字）按无效清单拒绝，不静默当未声明。
把关点：manager 加载前全查、host 与三后端复核、市场下载前预检 +
包内清单安装前复检（离线安装同样复检）。

## 4. 生命周期

```
发现目录 → 读 plugin.json → 版本/清单校验 → 拉起 bplc-plugin-host
→ 加载入口（native 工厂符号 / 脚本 get_info）→ Hello 握手
→ ready（注册解析器/订阅 feed/面板可用）→ 运行期消息
→ Shutdown（优雅退出，宿主给宽限后终止进程）
```

- 加载顺序：CLI `--plugins-dir`（或程序目录 `plugins/`）先、
  市场安装目录后；同名后加载者胜。
- `meta.json` 的 `enabled=false` 插件被静默跳过；市场对话框里
  切换启用在关闭对话框重载后生效。
- 心跳：主程序发 `Ping`、host 回 `Pong`；心跳超时插件被禁用
  （状态未加载）；重载插件可复活（按磁盘 `enabled` 重建）。
- 解剖重置：新采集/回放/协议切换/导入重建分发器时广播
  `ResetDissector`（MsgType 31，best-effort 无回复）；插件须清
  跨帧状态（重组、累计统计）。native 入口
  `IDissectResetPlugin::dissect_reset()`，脚本 `on_dissect_reset()`。
- 帧选择通知（脚本）：`on_frame_selected(index, forceHistory)`，
  形状见 `HOST_API.md` §3。
- 单实例：每个插件只在 host 进程里有一份，面板/解析/总线
  同走 IPC（面板喂帧 `PanelFrame` 61、文本 62/63、帧选中 64、
  主题/语言 65、host 回调 66/67、统计/告警 68/69、面板重置 70）；
  主进程不载入第二份，native `.so` 只进 host。新采集等重置时先
  `PanelReset`（后端完整重初始化、面板状态清零）再 `ResetDissector`。
  生效外置解析器同帧只剖一次（PanelFrame 与 ParseRequest 去重），
  统计/告警在那一次记账；导出重剖（probe）不计统计。

## 5. 线格式与消息表（理解用，host 代发代收）

`Envelope{wire_format_version, message_type, payload}`：payload 是
对应具名 message 的序列化字节。当前 wire=11、最小支持 11：低于
拒绝（文案含双方版本），高于照常接受（未知字段 protobuf 容忍）。
单帧上限 **1 MiB**：超帧流式丢弃、不断开不停用（大
`ParseResponse` 超帧按协议错误停用插件，字段树别无节制膨胀）；
声明长度超 64 MiB 视为流失步并断开。未知 `message_type` 只忽略
计数、不停用。

| 值 | 名称 | 方向 | 说明 |
|---|---|---|---|
| 1 | `Hello` | host→app | 握手：api_version（最低要求）、name、protocol_id、wire_version、capabilities、min_host_wire |
| 2 | `HelloAck` | app→host | ok、reason、registration_id、host_wire_version、host_api_version |
| 10 | `ParseRequest` | app→host | 解析请求（§6.1） |
| 11 | `ParseResponse` | host→app | `{seq, ok, result, msdu_state}`（§6.2） |
| 12 | `MsduInfoFeed` | app→host | feed 广播，best-effort（§6.4） |
| 13 | `ParserActivated` | app→host | 激活/切回通知，best-effort（§7.2） |
| 20/21 | `Ping`/`Pong` | 双向 | 心跳（Pong seq 不符只计数不停用） |
| 30 | `Shutdown` | app→host | 优雅退出 |
| 31 | `ResetDissector` | app→host | 解剖重置广播，best-effort |
| 50/51 | `RenderRequest`/`RenderResponse` | 双向 | 图形重绘，响应回 PNG 字节（§8） |
| 52/53 | `GraphicsEventMsg`/`EventAck` | 双向 | 鼠标/滚轮/缩放事件 |
| 54 | `RequestRedraw` | host→app | 插件主动请求重绘，best-effort |
| 60 | `PluginMessage` | 双向 | 插件总线（§9） |
| 40 | （退役 reserved） | — | 原 Error 死类型，编号永不复用 |

### 5.1 握手 Hello 与能力位

host 按清单生成 `Hello{api_version, name, protocol_id, wire_version,
capabilities, min_host_wire}`（`min_host_wire` 取清单
`min_wire_version` 与最小支持 11 的较大者），主程序回
`HelloAck{ok, reason, registration_id, host_wire_version,
host_api_version}`。只有握手 ok 且声明 `has_parser` 的插件才拿到
`registration_id` 并注册进下拉框、才可被选中。

| 位 | 清单字段 | 作用 | 未声明时 |
|---|---|---|---|
| bit0 | `has_parser` | 注册外置解析器 `(Ext)` | 不注册，仍 ready，可作面板/feed 订阅者 |
| bit1 | `subscribe_msdu_info` | 订阅 feed | 一条 feed 都收不到，其余不受影响 |
| bit2 | `provides_windows` | 自带窗口，宿主隐藏五视图并发激活通知 | 不隐藏、不发通知；native 结果渲染在宿主界面，**脚本解析器未声明则加载告警**（须自带窗口，§7.2） |

未知能力位（未来能力）一律忽略、不拒绝：已知位照常生效。

## 6. 输入输出契约（核心）

### 6.1 解析输入 ParseRequest

`ParseRequest{seq, frame(BplcFrame), msdu_state, filter,
display_context}`：

| 字段 | 内容 | 作者须知 |
|---|---|---|
| `seq` | 请求序号 | 响应必须原样回填 |
| `frame.data` | 去转义后的帧体字节 | 解析主体 |
| `frame.raw_wire` | 原始线上字节（0x3C..0x3E 转义形态） | 须回填到结果（§6.2） |
| `frame.meta` | `PhysicalMeta`：timestamp（NTB 25MHz tick）、phr_mcs、option、channel、is_rf、epoch_ms 等 | 时间唯一字段是 `epoch_ms` |
| `frame.mpdu` | 宿主已解的 `MpduInfo` 帧头（75 字段，含 `net_id`、`src_tei`、`sof_kind` 等） | 不要对这些字段重解原始字节 |
| `frame.accepted`/`error_reason`/`msdu_present`/`msdu_summary`/`topo_event` | 宿主侧帧状态与展示子集 | `topo_event` 入参是展示子集，不是全量事件 |
| `msdu_state` | 跨帧重组状态（buffer/received_count/expected_len/complete/reasm_proto） | 上一帧回传的原样带回；`reasm_proto` 代际标记必须往返 |
| `filter` | 用户过滤条件 `ParseFilter` | 按需尊重 |
| `display_context` | `{row_index, now_ms}` | 显示上下文/宿主时间 |

脚本侧 `parse(frame)` 的 `frame` 对象：`data`/`rawWire` 字节数组，
`meta`/`mpdu`/`msduState`/`filter`/`displayContext` 为 proto 全字段
camelCase（新字段自动出现），另有 `index`/`epochMs`/`arrivalUs`/
`accepted`/`rejectReason`/`msduPresent`/`msduSummary`/`topoEvent`
（展示子集）。形状与别名表见 `HOST_API.md` §4。

### 6.2 解析输出 ParseResponse / ParseResult

`ParseResponse{seq, ok, result(ParseResult), msdu_state}`：

- `seq` 必须回填请求值；`msdu_state` 回传更新后的重组状态。
- **正常拒帧**：`ok=true` 且 `result.accept=false` +
  `reject_reason`。native `parse()` 返回 false / `ok=false` /
  脚本抛错是插件错误（协议错误路径），不要用它表达拒帧。
- `result.raw_wire` 与 `result.payload_for_log` **必须原样回填**
  请求帧对应字节，宿主不兜底（脚本侧由宿主回填）：两者都空的帧
  被 `.bin` 导出静默跳过；`payload_for_log` 空还让裸 hex 导出
  跳过、Hex 视图与字段树坐标无基准。只填 `payload_for_log` 时
  `.bin` 按它重构帧体；只填 `raw_wire` 时 `.bin` 原样导出但裸
  hex 跳过。导出只存原始帧、不存解析字段，导入按当前选中协议
  重解析。
- **字段树**：界面协议树与 CSV 字段树列渲染 `result.dissect_fields`
  （`DissectField`，坐标相对 `payload_for_log`）；只填
  `msdu.tree`（`FieldNode`，坐标相对 `msdu_body`）界面不渲染、
  显示占位文案。两个都填或只填 `dissect_fields`。深度上限 64、
  节点 10000，超限按损坏响应停用插件（脚本超 64 层该帧报错、
  后端仍可用）。`severity`：0 无 / 1 提示 / 2 警告 / 3 错误。
  `dissect_fields` 不进换页盘块：界面点击换页帧仍占位；CSV 导出
  勾选字段树列时宿主把插件帧重新送当前选中外置解析器解剖
  （`MsduState` 随导出顺序推进），失败保留占位、不禁用不停采集；
  帧不记归属，改选另一外置解析器后用当前选择重剖。
- `result.msdu`（`MsduInfo`，`present=true`）进 TOPO/feed/列表：
  `summary`、`tei_mac_pairs` 学习对、`topo_event` 等（§6.3）。
  feed 广播的就是这份 `MsduInfo`（不含 tree/msdu_body 两槽）。
- `result.beacon` 是 BEACON 载荷解析，其 `topo_event` 不进 TOPO。
  信标时隙规划填 `beacon.slot_plan`（脚本 `slotPlan`，字段 30，
  append-only 不升 wire）；feed 只发 `present=true` 的 MSDU，
  信标帧时隙规划不进 feed。
- `result.display_delta_us`：-1 = 宿主回退 NTB 差算法。
- 脚本返回可带 `accept/rejectReason/summary/mpdu/fields/msduState/
  msdu/topoEvent`：`msdu` 为 `MsduInfo` 全字段 camelCase，顶层
  `topoEvent` 等价 `msdu.topoEvent`；未填标量保留宿主哨兵缺省
  （脚本侧不需手写哨兵）；`msdu.present` 恒 true；未知键被忽略；
  旧形状（只 `accept/summary/fields`、旧字段名别名）行为不变。
  注意脚本 `fields` 只进 `msdu.tree`，**宿主字段树不渲染它**
  （界面只渲染 `dissect_fields`）——这正是脚本解析器必须声明
  `provides_windows` 自带字段树/hex 的原因（§7.2）。

### 6.3 拓扑事件义务（让 TOPO 正常显示）

- `mpdu.net_id` 是 **TOPO 总闸**：为 0 的帧不进 TOPO（事件丢弃、
  不做信道观测与重启采样），只进列表与 feed。事件
  `nid`/`epoch_ms`/`frame_index` 由宿主覆写，`is_rf/is_rf_known`
  由宿主推导，`desc` 原样保留进路由变更表。
- 事件填 `msdu.topo_event`（首事件）+ `msdu.topo_extra_events`
  （多站点帧其余事件，消费方两者都读）。**不填 = 无事件**，TOPO
  不产生节点变化。proto3 枚举缺省 0 是 `DISCOVER_LIST` 不是
  「无事件」：缺席/全空事件（含空元素）宿主归一为 `kind=OTHER`
  加哨兵缺省；裸 `kind=DISCOVER_LIST` 不带载荷按无事件处理，
  真实发现列表必须带 `nodes`/`routes` 等载荷。
- 每种 `kind` 必填载荷（全表见 `.proto` 枚举注释）：

  | kind | 必填载荷 | 在线证据 |
  |---|---|---|
  | `DISCOVER_LIST`(0) | nodes/routes/up_routes、discover_src_tei+neighbor_teis、cco_mac 等 | 是 |
  | `ASSOC_REQ`(1) | nodes={(tei 或 0, mac)}（tei=0 未分配、入网中） | 否 |
  | `ASSOC_CNF`(2)/`ASSOC_GATHER_IND`(3)/`ASSOC_IND`(4) | nodes+routes（tei→proxy_tei）+cco_mac | 是 |
  | `CHANGE_PROXY_REQ`(5) | nodes/routes（只记录，确认才改拓扑） | 请求方是 |
  | `CHANGE_PROXY_CNF`(6) | routes={(child, 新 proxy)} 或 child_teis+link_type | 是 |
  | `LEAVE_IND`(7) | leaves=离网 MAC 列表 | —（离线） |
  | `SUCCESS_RATE`(8) | comm_rates | 是 |
  | `OTHER`(11) | 无事件；simple_head 时可带信道观测（见下） | 观测是 |
  | `POWER_OFF`(13) | nodes={(tei,0)} 或 leaves | —（离线） |
  | `POWER_ON`(14) | 同上；只记录、不改状态、不复活 | 否 |
  | `CCO_RESTART`(9)/`STA_RESTART`(10)/`CHANNEL_INFO`(12) | **宿主内部记录，解析器不得填** | — |

- **哨兵值必须显式写**（native/进程外）：proto3 标量无 presence，
  填了 `msdu`/`topo_event` 后没写的标量读作 0 不是哨兵，宿主
  不猜。缺失写哨兵：`proxy_tei=0xFFFF`、各速率/`link_type`/
  `restart_count=-1`、`module_type=0xFF`、
  `msdu_src_tei/msdu_dst_tei/msdu_send_type=-1`、
  `restart_count`（MsduInfo）等 0xFF 组、`mme_type=0xFFFF`、
  `total_len/cascade_break_len=-1`（全表见 `.proto` 注释）。
  写错后果具体：`restart_count` 不写读作 0 被当真实重启计数
  采样；`link_type` 不写读作 0（载波）在关联确认类事件上被
  锁定为入网链路。唯一例外：`proxy_tei=0`（TEI 未分配）TOPO
  按无代理处理，不建占位、不假复活。不填 `msdu`/`beacon`
  子 message 时宿主保留缺省（`present=false` 加整组哨兵）。
  脚本侧未填标量保留宿主哨兵，无此义务。
- `simple_head=true` 且 `present=true` 时宿主还从 `topo_event`
  读信道观测（`neighbor_rates`/`neighbor_snrs`/`rssi_entries`/
  `proxy_tei` 站点属性，`kind=OTHER` 也读，上报方取
  `mpdu.src_tei`）：真实观测会把上报节点置在线（离线复活并
  留「信道观测」记录）——只能填帧内真实数据。
- 每帧 `present=true` 还采样发送方身份
  （`msdu_src_tei`/`msdu_src_mac`/`restart_count`）：普通数据帧
  发送方与离线节点吻合时复活（留「普通数据帧」记录），重启
  计数按发送方 MAC 跟踪。未知就留 `msdu_src_mac=0` /
  `restart_count=0xFF`，不要填猜测值。
- 普通数据帧身份复活即时呈现：纯复活帧也发
  `live_state_changed`，信号带该 NID 全量快照，不区分
  推测（身份吻合）/显式（关联请求/确认、离网、发现列表
  等拓扑事件）。已在线节点的后续普通帧不重复发、不重复
  留复活记录。
- 在网节点数口径：只统计 `status == Online` 的 STA，不含 CCO
  （TEI=1）、入网中与离线（后两者另行小字显示）。

### 6.4 MsduInfo feed（二次分析输入）

帧周期、信号覆盖率一类二次分析订阅 feed，不需要自己做解析器：

1. 清单声明 `"subscribe_msdu_info": true`（能力位 bit1），
   未声明一条都收不到。
2. 入口：native `IMsduFeedPlugin::on_msdu_info(bytes)`
   （`MsduInfoFeed` protobuf 字节）；js/lua `on_msdu_info(msdu)`
   （proto 全字段 camelCase + `msdu.meta`，旧字段名别名保留，
   差异表见 `HOST_API.md` §3；`kind=OTHER` 且不带信道数据时
   `topoEvent` 为 null，带信道数据的（如南网单跳无线发现列表）照常
   投递，`kind` 为 `"other"`，信号字段见 `HOST_API.md` §4）。
3. 发送口径：只发被接受且 `msdu.present=true` 的帧；内容为标量 +
   摘要 + TEI/MAC 学习对 + 拓扑事件，不含字段树与原始 MSDU 体
   （两槽恒空）。内置与外置解析器都发：Ext 生效时广播其
   `ParseResult` 里的 `MsduInfo`，来源看 `FrameMeta.protocol`
   插件位 `0x80`（`FrameMeta.sof_kind` 为源帧 SOF 分类）。
   广播给全部订阅者，解析器自己订阅也收到自己帧。
4. best-effort：无 seq、无确认、不重传，慢订阅者背压下被跳过
   （解析器插件待写上限 64 KiB，其余 256 KiB、排队 1 MiB）；
   回调须快速返回。关联显示行用
   `(meta.epoch_ms, meta.ntb_timestamp, meta.arrival_us)`。

最小订阅例（js，清单加 `"subscribe_msdu_info": true`）：

```js
var lastByTei = {};
function on_msdu_info(msdu) {
    // 帧周期统计：按源 TEI 记录相邻帧时间差
    var tei = msdu.msduSrcTei;
    if (tei >= 0 && lastByTei[tei] !== undefined) {
        var periodMs = msdu.meta.epochMs - lastByTei[tei];
        // ... 累计 periodMs 做周期/覆盖率分析 ...
    }
    if (tei >= 0) lastByTei[tei] = msdu.meta.epochMs;
}
function on_dissect_reset() { lastByTei = {}; }
```

## 7. 外置解析器规范

### 7.1 注册与选择

- 身份键是 `name`：插件以 `name` 独立加载/重启/显示状态；
  `protocol_id` 只是解析器注册属性。纯分析/面板插件不填
  `protocol_id`、不声明 `has_parser` 时只订阅 feed/面板，
  不注册、不进下拉框（脚本可不定义 `get_info`/`parse`，
  `get_info().protocolId` 与清单同为空即可；native 纯分析
  实现 `IMsduFeedPlugin` 即可）。
- 同 `protocol_id` 不同 `name` 的两个解析器插件可共存 ready，
  但注册归属唯一：先握手者注册进下拉框，后到者注册失败、
  仍 ready（可作 feed/面板），`HelloAck.registration_id` 为空；
  生效解析的 parse 落到归属者。归属者失效后后到者不会自动
  接管，须重启后到者重新注册。
- 声明 `has_parser` 且握手 ready 后，协议以
  `<protocol_id> (Ext)` 进下拉框，与同名内置并列两条；注册表/
  下拉框按「协议 id + 归属」区分，工厂按用户选择（带归属）取。
- **不得覆盖内置**：注册内置 id 直接拒绝并告警；经注册表取到的
  内置协议恒为内置实现。
- 未声明 `has_parser` 或握手未 ready：下拉框里没有该协议。

### 7.2 自带窗口（provides_windows）

- 声明 `has_parser` + `provides_windows`：被选中并应用时宿主
  隐藏自有五视图（tableview/goto/过滤/字段树/字节视图；TOPO
  独立窗口不动），并在**选择应用时**（不等首帧）发
  `ParserActivated{active=true}`，切走发 `false`；插件收到后
  自己开/关窗。native 入口
  `IParserActivatedPlugin::on_parser_activated(bool)`，脚本
  `on_parser_activated(active)`（仅 provides_windows 插件收到）。
- 未声明时宿主不隐藏、不发通知，`ParseResult` 直接渲染在宿主
  界面——native 解析器可走这条。
- **脚本（js/lua）解析器必须声明 `provides_windows` 自带窗口**：
  自带界面/字段树/hex。脚本 `parse` 返回的 `fields` 只进
  `msdu.tree`，宿主字段树不渲染它，未声明时选中该协议宿主
  五视图照常显示但字段树/hex 无脚本内容。加载时脚本
  `has_parser` 未声明 `provides_windows` 会明确告警
  （日志点名插件），不静默；仍可加载运行，但界面义务在作者。
  示例 `js_echo`/`lua_echo` 未声明，加载时会触发该告警，
  它们只演示 parse 形状，不是合规的自带窗口解析器。

### 7.3 native 解析器接口

根接口 `IPlugin`（`id/display_name/version/description/author/
initialize/shutdown` + `query_interface` 查可选能力接口），
能力接口按 `InterfaceKind` 查（数值冻结只增）：Parser=1、
Graphics=2、MsduFeed=3、ParserActivated=4、DissectReset=5、Bus=6。
虚表只尾部追加。导出两个工厂符号（旧 QPluginLoader/IID 结构体
接口不兼容，无工厂符号的库加载时明确拒绝）：

```cpp
BPLC_PLUGIN_EXPORT bplc_plugin::IPlugin* bplc_create_plugin() {
    return new MyPlugin();
}
BPLC_PLUGIN_EXPORT void bplc_destroy_plugin(bplc_plugin::IPlugin* p) {
    delete p;
}
```

`IProtocolParserPlugin::create_parser()` 返回独立
`IParserInstance`（调用方拥有、delete 释放）；其
`parse(request_bytes, &response_bytes, &error)` 入参
`ParseRequest` 字节、出参 `ParseResponse` 字节（§6）。
完整可运行实现：`sdk/examples/echo_parser/echo_parser.cpp`
（接受所有帧、回演示字段树；不填 net_id/拓扑事件，帧只进列表，
要 TOPO 显示按 §6.3 补）。图形+解析合一例：`cpp_coverage`。

### 7.4 崩溃、超时与停采集（行为规范）

- 生效中的外置解析器**崩溃或解析超时**：主程序**停止采集**，
  只状态栏提示、不弹窗；**不自动回退内置、不自动重启采集**，
  等用户重新选择协议；崩掉的插件从下拉框移除，插件列表显示
  未加载。空闲时只提示不可用。
- 协议错误（非法 protobuf、seq 不回填、字段树超预算、大响应
  超帧等）按插件错误停用；用户主动禁用维持旧重建回退口径。
  与崩溃/超时口径不对称是既定行为，不要依赖自动回退。
- 正常拒帧（`accept=false`）不停采集、不停用。
- 脚本单调用超预算（Lua 2 亿指令 / JS 3 秒）：该帧被拒
  （错误为拒帧原因），插件继续运行。脚本在 worker 线程跑，
  不要长阻塞；`parse` 须快速返回，feed/总线回调同理。

### 7.5 js/lua 解析器最小例

```js
function get_info() {
    return { protocolId: "MYPROTO_2024", displayName: "My Protocol" };
}
function parse(frame) {
    if (!frame.data || frame.data.length === 0)
        return { accept: false, rejectReason: "empty frame" };
    return {
        accept: true,
        summary: "MyProto: " + frame.data.length + " bytes",
        mpdu: { frameType: 1 },
        fields: [{ name: "MyFrame", value: "", relStart: 0,
                   relLen: frame.data.length, children: [] }]
    };
}
```

Lua 同形（`frame.data` 是 1-based 数组，字段名相同）。
`host.*` API：`host.jumpToFrame(i)`、`host.getSetting(k, d)`、
`host.getEnv(name)`、`host.showTable(...)`（仅 JS）、
`host.sendPluginMessage(to, topic, text)`；全部 fire-and-forget、
无返回值（getSetting/getEnv 除外），参数非法静默忽略。
环境变量：`BPLC_APP_VERSION`/`BPLC_API_VERSION`/`BPLC_PLUGIN_DIR`/
`BPLC_DATA_DIR`/`BPLC_LANG`/`BPLC_THEME`。回调（定义了才调）：
`on_frame_selected`、`on_msdu_info`、`on_parser_activated`、
`on_dissect_reset`、`on_plugin_message`。最小例
`sdk/examples/js_echo/`、`lua_echo/`。

## 8. 图形面板规范

- native：实现 `IGraphicsPlugin`（`has_graphics/preferred_size/
  render_png(w,h,&png,&error)/handle_event(GraphicsEvent 字节)`），
  `render_png` 回 **PNG 字节**（内部可用任意绘图库含 Qt）；
  `handle_event` 返回 true 表示需要重绘；`set_redraw_callback`
  注入主动重绘回调，`set_dark` 收主题切换。例 `cpp_coverage`。
- js/lua：`render(p,w,h)` 用 painter 桥绘制
  （`clear/set_font/set_pen/fill_rect/draw_rect/draw_text` 等），
  `on_event(type,x,y,button,modifiers,delta,width,height)` 收
  事件；宿主转 PNG，线上同为 `RenderRequest{seq,width,height}`
  → `RenderResponse{seq,ok,image_png}`。例 `js_graphics`、
  `lua_graphics`、`js_topo`。
- 清单声明 `"graphics": true`（可再加 `"panel": "topo"` 等）；
  声明了但无图形实现 = 加载失败点名原因、不静默降级。native
  有接口但 `has_graphics()` 返回 false 时面板降级为
  stats、解析保留。未声明 graphics 正常加载（缺省面板 stats）。
- 渲染响应尺寸上限：主程序按请求的 `width/height` 校验，图不得超出
  **2 倍**（放宽给按物理像素绘制的后端）；超出则本帧按失败丢弃并计数
  （防几 KB 的 PNG 解出上亿像素），插件不因此被禁用。

## 9. 插件总线规范

插件间通讯经主程序中转、按插件 `name` 寻址，无直接 socket：
`PluginMessage{from,to,topic,payload}`，`from` 由主程序覆写为
发送方清单名防冒充，目标不存在静默丢弃。payload 不透明，
约定 UTF-8 JSON 自行协商。按名只投递一次（含自寻址：发给自己
也会收到一次）。

限额（主程序入口强制，超限丢弃计数）：

- 单条 payload ≤ **512 KiB**（小于 1 MiB 帧上限，恰好上限的
  payload 加头部装得进一帧）；
- 每发送方 ≤ **100 条/秒**，**滑动窗口**（任意 1 秒窗口内至多
  100 条，固定窗口边界 2 倍突发已被堵死）；超限告警每发送方
  每秒至多一次。

入口：native `IPluginBusAware`（`set_bus_sender` 注入发送函数 +
`on_plugin_message(from,topic,payload字节)`，含 NUL 不截断）；
脚本 `host.sendPluginMessage(to,topic,text)` +
`on_plugin_message(from,topic,text)`（JS 文本 UTF-8，Lua 原始
字节串）。

## 10. 打包、发布与市场规范

### 10.1 打包

```bash
cd build/echo-parser && zip -r ../echo-parser-1.0.0.zip plugin.json libecho_parser.so
```

- zip 根目录直接放 `plugin.json` + 入口文件（及资源、
  `README.md`）；不要多套一层目录。
- zip 安全限制：条目路径不得绝对/带盘符/UNC/反斜杠/`..`；
  至多 4096 条目、单条 64 MB、总计 256 MB，超限整包拒绝。
- 开发期免打包：插件目录放程序目录 `plugins/<name>/`
  （或 `--plugins-dir` 指定），重启/重载即加载。

### 10.2 离线安装

主程序「插件 → 插件市场 → 从文件安装」选 zip：校验清单有效 +
入口文件存在 + 最小版本复检后装入
`<程序目录>/plugins/<name>/`（AppImage 改用户数据目录；Linux
目录不可写时请求 pkexec 提权）。同名重装 = 更新。离线安装无
feed 可比，不做 sha256 校验——只装可信来源的包。

### 10.3 官方市场发布

市场 feed（`market.json`，官方仓 `BPLC_Plugin_Market`）每版本
条目：`version/url/sha256/size/min_app_version/min_api_version/
min_wire_version/updated_at/platforms`（形状见 `MARKET.md`）。

- `sha256` 是 zip 的十六进制摘要，市场安装**强制校验**、对不上
  拒装；feed 条目没写有效 sha256 的版本不可安装。发布时算好：
  `sha256sum my-plugin-1.0.0.zip`。
- `platforms` 填支持平台（`linux-x86_64`/`windows-x86_64`/
  `linux-arm64`/`windows-arm64`/`macos-arm64`/`macos-x86_64`，
  按宿主构建的 os-arch）；缺省/空 = 全平台（脚本插件）。
  客户端只提供与当前平台兼容的最新版本，无兼容版本的条目隐藏。
  native 一个 zip 放多平台二进制 + 裸名 `entry`。
- `min_*` 是要求的最低宿主版本，低于它的宿主下载前拒装
  （文案含双方版本），包内清单再复检。

### 10.4 社区发布（GitHub topic 发现）

1. 包 zip 放可达的 HTTP(S) 处（如自己仓库的 GitHub Releases）。
2. 仓库默认分支根目录放 `market.json`（与官方 feed 同 schema）。
3. 给仓库加 topic **`bplc-plugin`**。仓库须公开、未归档、非
   fork；官方仓不作社区条目陈列。社区发现默认开。

社区规则（客户端与聚合目录同口径）：

- 每版本必须带有效 `sha256` 且包地址为 **https**（http 拒绝）；
  无合格版本的插件不陈列。下载后 sha256 校验与官方相同。
- **身份即来源**：更新只认同名 + 同来源（官方安装只跟官方
  feed，社区安装只跟来源仓库）；异源同名永不作为更新推送。
  两社区仓同名**并列陈列**（按 stars 排序）；显式安装异源
  同名会先确认「将替换已安装的 X（来源 …）」再替换。
  官方 feed 已有同名时社区条目隐藏（官方胜）。
- `author` 强制为仓库 owner，`market.json` 里写的 author 被
  忽略、防冒充；卡片带橙色**「未审核：owner/repo」**徽标，
  `display_name`/`description` 是包自述、详情标明未经审阅；
  `readme_url` 须 https。安装/更新社区插件要确认未审核，
  native 插件警告更强（以应用权限运行、不在脚本沙箱内）。
- 来源链：官方聚合目录 `dist/community.json` 优先（每 30 分钟
  聚合），不可用时回落 GitHub 实时搜索，再回落磁盘缓存/会话
  结果。作者无需为聚合做任何事，打 topic 即可（约 30 分钟内
  出现）。状态行标明来源：聚合目录/实时搜索/缓存/加载失败。
- **镜像规则与官方校验锚定**：社区实时发现与包下载（仓库
  `market.json` 及其 README/包地址）一律直连源站、**不走镜像**
  （镜像可把 feed 与 sha256 一起改）。官方聚合目录
  `dist/community.json` 与官方 feed 可走镜像回落（中国大陆无法
  直连时才走，`auto` 模式按出口地区判定），来源不限：加载前先
  直连官方校验服务器取清单
  `https://market.aron566.dpdns.org/api/manifest`（永不走镜像，
  `BPLC_MARKET_ANCHOR_URL` 可覆盖、`off` 关闭），两文件下载字节
  的 SHA-256 须等于清单值（清单地址须与实际请求文件一致），
  社区包 sha256 在目录内，仅当目录锚定成功时信任链才闭合。对
  不上硬失败：拒用该文件并报错点名期望/实际/来源，不回落镜像
  自带校验和/缓存/实时搜索（官方列表只剩内置副本）。服务器不
  可达、清单未发布（sha256 为 null）或地址不一致时，该文件回
  落现状并明示未锚定，不得显示为已验证。状态行分别标明官方
  列表与社区来源的锚定状态，一方已锚定不概括另一方；社区来
  自自定义聚合目录、实时搜索、未锚定缓存或本会话结果时明示
  未锚定（自定义目录不误报校验服务不可达）。官方 feed 与聚合
  目录的磁盘缓存保存原始字节、其 SHA-256 与下载时锚定状态，
  回落用缓存时复核标记（及本轮取到且已发布的清单）通过才可
  显示已锚定，无标记的旧缓存一律按未锚定。

## 11. 兼容义务（作者与宿主双方）

宿主义务（作者可依赖）：

- `.proto` 字段只增不改：新字段新字段号，删字段 `reserved`
  号与名，禁止改类型/改语义；MsgType 编号、能力位、枚举只
  尾部追加，退役编号（40）永不复用，枚举 0 值语义不变。
- 未知字段/未知消息类型/未知能力位一律容忍，不拒绝不停用。
- native 虚表只尾部追加；已发布插件在宿主演进后仍可加载
  （最小支持版本口径）。旧架构插件（wire ≤10、QDataStream
  载荷、结构体直传）不兼容、明确拒绝。
- 脚本 API 纯增量：新 `host.*` 方法/回调只新增，旧形状与旧
  字段名别名保留；新 proto 字段自动出现在脚本对象里。

作者义务：

- 只声明实际用到的能力位与最低版本；不要把 `api_version`/
  `min_wire_version` 写得高于实际需要（会挡住旧宿主用户）。
- 读 proto 对未知字段保持默认容忍，不要开严格未知字段检查；
  返回对象里未知键会被宿主忽略，但不要依赖未发布字段。
- 哨兵、回填、拓扑载荷按 §6 写全；不要填猜测值
  （身份/计数未知留哨兵）。
- 回调快速返回；大字段树控制规模（深度 64/节点 10000、
  单帧 1 MiB）；总线遵守 512 KiB + 100 条/秒。
- 新功能靠能力位区分，不要靠版本号猜宿主行为。

## 12. 安全规范

- **信任分级**：native 插件是完全受信代码（以应用权限运行，
  无沙箱）；js 无沙箱但有调用预算；lua 受限标准库（无
  io/debug/os.execute 等，require/dofile/loadfile 只限插件
  目录内、只接受文本 chunk，C 模块不可加载）。这不是安全
  边界（无内存上限），用户只应安装可信来源插件。
- 市场安装 sha256 强制校验（§10.3）；feed 本身无签名
  （Ed25519 官方签名未实现），信任锚是 sha256 + 来源身份 +
  未审核徽标，不要把 feed 内容当已审阅。
- 插件不得覆盖内置解析器、不得冒充总线 `from`（宿主覆写）、
  社区 author 不得冒充（强制 owner）。
- 限流与上限汇总：IPC 单帧 1 MiB、总线 512 KiB/条 +
  100 条/秒/发送方（滑动窗口）、feed 背压跳过慢订阅者、
  zip 4096 条目/单条 64 MB/总计 256 MB、字段树深度 64/
  节点 10000、脚本预算 Lua 2 亿指令/JS 3 秒。
- 清单 `entry` 与安装路径不得越出插件目录；安装/卸载/启用
  路径经宿主校验（直属子目录、真实路径不离开安装根）。

## 13. 构建与调试

### 13.1 SDK 随包内容

发行包根目录 `sdk/`：

```
sdk/
  plugin_wire.proto     # 发布契约（唯一）
  plugin_api/           # native 纯标准库头（7 个，零 Qt）
  docs/                 # 本手册 + PLUGIN_SDK / PROTOBUF_IPC / HOST_API / MARKET
  examples/             # 9 个示例（native 2 / js 3 / lua 4）
```

示例 `.pro` 是仓内构建文件，在 SDK 包里照下面独立命令构建，
不要直接跑 `.pro`。

### 13.2 native 独立构建（以 echo_parser 为例，Linux 已验证）

需要 protobuf 工具链：`protoc` 与运行库同大版本（宿主 vendored
v36.2；生成代码与运行库不要混大版本）。设 `PROTOBUF_ROOT` 指向
protobuf 安装前缀（含 `bin/protoc`、`include/`、`lib/`）；若其
libprotobuf 依赖 abseil 静态库，再设 `ABSL_ROOT`。在解压后的
包根目录执行：

```bash
export SDK="$PWD/sdk"
export PROTOBUF_ROOT=/path/to/protobuf   # 改成你的安装前缀
export ABSL_ROOT=/path/to/absl           # 无 abseil 依赖时可不设
mkdir -p build/echo-parser/gen
"$PROTOBUF_ROOT/bin/protoc" -I"$SDK" \
    --cpp_out=build/echo-parser/gen "$SDK/plugin_wire.proto"
g++ -std=c++17 -fPIC -shared \
    -DPROTOBUF_MESSAGE_GLOBALS_TEMPORARY_OPTOUT \
    -I"$SDK/plugin_api" -Ibuild/echo-parser/gen \
    -I"$PROTOBUF_ROOT/include" ${ABSL_ROOT:+-I"$ABSL_ROOT/include"} \
    "$SDK/examples/echo_parser/echo_parser.cpp" \
    build/echo-parser/gen/plugin_wire.pb.cc \
    -Wl,--start-group -L"$PROTOBUF_ROOT/lib" -lprotobuf \
    ${ABSL_ROOT:+"$ABSL_ROOT"/lib/libabsl_*.a} \
    -L"$PROTOBUF_ROOT/lib" -lutf8_validity -Wl,--end-group \
    -lpthread -o build/echo-parser/libecho_parser.so
cp "$SDK/examples/echo_parser/plugin.json" build/echo-parser/
```

- `-DPROTOBUF_MESSAGE_GLOBALS_TEMPORARY_OPTOUT` 是 protobuf
  v36.2 的 ABI 开关，与宿主侧一致；换大版本时复核。
- 系统共享 libprotobuf 可省 `ABSL_ROOT` 与 `--start-group`；
  静态库 abseil `.a` 须包在 `--start-group/--end-group` 里。
- Windows MinGW 同理：产物 `echo_parser.dll`，链接段另加
  `-ladvapi32 -ldbghelp`（后者在 `--end-group` 之后）；清单
  `entry` 填裸名时同一 zip 放双平台二进制。
- 插件内部可用任意库（含 Qt 绘图生成 PNG，见 `cpp_coverage`），
  接口边界只认字节；引入 Qt 须自保目标机运行库，纯标准库 +
  protobuf 最省事。
- 构建产物目录即插件目录；打 zip 即可离线安装或上市场（§10）。
- 脚本插件不需要构建：`plugin.json` + 入口脚本打 zip。

### 13.3 故障排查

| 现象 | 先查 |
|---|---|
| 插件列表状态不是 ready | 状态串点名原因；核 `plugin.json` 必填与 `entry` 文件在包里、native 依赖 `ldd` 无 not found、工厂符号导出 `nm -D lib*.so \| grep bplc_` |
| 下拉框没有你的协议 | `has_parser` 未声明、握手未 ready，或同 `protocol_id` 已被另一插件注册（归属唯一，重启本插件重试）；纯分析插件本就不进下拉框 |
| 加载日志告警 provides_windows | js/lua 解析器未声明自带窗口：补 `provides_windows: true` 并自带界面/字段树/hex（§7.2） |
| 选中后停采集 | 生效解析器崩溃/超时/协议错误（大响应超帧、字段树超预算、seq 不回填、非法 protobuf）；不自动回退，修好后重新选择；拒帧用 `accept=false` |
| TOPO 没节点 | `mpdu.net_id` 为 0、`topo_event` 没带载荷、哨兵没显式写（§6.3） |
| feed 收不到 | `subscribe_msdu_info` 未声明；拒帧与 present=false 本来不发 |
| 导出丢帧/字段树占位 | `raw_wire`/`payload_for_log` 没回填，或只填 `msdu.tree` 没填 `dissect_fields`（§6.2） |
| 市场装不上 | feed 版本缺有效 sha256、平台不兼容、min_* 高于宿主（文案含双方版本） |

## 14. 示例索引

| 示例 | runtime | 演示什么 |
|---|---|---|
| `echo_parser` | native | 最小外置解析器：工厂符号 + ParseRequest/Response 字节 |
| `cpp_coverage` | native | 解析 + 图形面板（render 回 PNG）、topo 面板 |
| `js_echo` / `lua_echo` | js/lua | 最小脚本解析器：get_info + parse + 字段树 |
| `js_graphics` / `lua_graphics` | js/lua | 图形面板：render(p) + on_event |
| `js_topo` | js | topo 面板 + settings + host.jumpToFrame |
| `lua_diag` / `lua_report` | lua | diag/report 文本面板 |

示例均未声明 `subscribe_msdu_info`/`provides_windows`（能力位
缺省关）；要试 feed/自带窗口，在示例清单上加对应字段并实现
§6.4/§7.2 入口即可。`js_echo`/`lua_echo` 作为脚本解析器未声明
`provides_windows`，加载时会告警（§7.2）。示例清单声明当前值
（api 1 / wire 11 / app 2.4.3），新插件照此起步、按实际需要调。

## 15. 发布前自检清单

- [ ] `plugin.json` 必填齐全，`name` 合法，`entry` 文件在包内
- [ ] 能力位只声明实际用到的；最低版本不高于实际需要
- [ ] 脚本解析器已声明 `provides_windows` 并自带界面/字段树/hex；
      纯分析插件可不填 `protocol_id`
- [ ] 拒帧走 `accept=false`；`seq`/`msdu_state` 回填往返
- [ ] `raw_wire`/`payload_for_log` 回填；字段树填 `dissect_fields`
- [ ] TOPO：`net_id` 非 0、事件带载荷、哨兵显式写、不填猜测值
- [ ] feed/总线/图形回调快速返回；规模在上限内
- [ ] zip 根目录直放文件；市场条目 sha256 与 zip 一致、https
      地址、platforms/min_* 填对；社区仓打 `bplc-plugin` topic
- [ ] 在干净环境离线安装一遍并选中运行（native 查 `ldd`）
