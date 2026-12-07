# A-1 MsduInfo feed 回归探针

验证内置解析结果经 protobuf feed 发给订阅插件：字段与直接走内置解析
逐字段一致（重定向的 A-11），`present==false` 的帧不发，未订阅的对照
插件收不到任何东西。

## 运行

```bash
bash build.sh   # ASan+UBSan 构建到 ./build/msdu_feed_probe/
./build/msdu_feed_probe/msdu_feed_probe \
  ../../frames/frame-probe/nw_frame_20261022_full.bin \
  ../../frames/frame-probe/nw_frame_20261022.bin \
  ../../protocol-nw/learn-probe/crafted/craft_gather.bin \
  ../../protocol-nw/learn-probe/crafted/craft_cascade.bin
```

`probe_suite.sh` 的 `p_plugin_msdu_feed_probe` 会按上面顺序传四个输入文件。

## 场景

- **NW_2021**：串口抓包 `nw_frame_20261022_full.bin`（present==true，应用层
  报文 BID=0x02）与 `nw_frame_20261022.bin`（present==false）；断言订阅者
  只收到 1 条（粒度 b②）。
- **NW_2026**：手造帧 `craft_gather.bin`（AssocGatherInd 拓扑事件，
  tei_mac_pairs=2）与 `craft_cascade.bin`（级联，tei_mac_pairs=4，
  orig_srcs=1，orig_dsts=2，cascade=true）；断言 pairs/topo/orig/cascade
  逐字段往返一致。NW_2021 的入库抓包里没有带 pairs/topo 的帧（已扫过
  全部 frame-probe `.bin`），故富字段场景改走 NW_2026 手造帧；两个解析器
  都是内置，feed 挂点对两者一视同仁。

## 机制

可执行文件自复制为 `bplc-plugin-host`，`--socket` 进入 fake-host 模式：
按清单声明发 Hello（含 `subscribe_msdu_info` 能力位），收到
`MsduInfoFeed` 后用 `plugin_feed::decode_msdu_feed` 解码，写进插件目录的
`feed.jsonl`。主程序侧起真实 `PluginManager` + 真实 `DispatcherWorker`，
同步喂帧；再把 `feed.jsonl` 的每一行与同帧同序直接走内置解析得到的
“期望”逐字段比对。`prepare_entry` 用桩（返回空条目，不链接
`entrybuilder.cpp`）。

旧代码（无 feed 挂点）跑本探针：订阅者收到 0 条，条数断言 FAIL。
