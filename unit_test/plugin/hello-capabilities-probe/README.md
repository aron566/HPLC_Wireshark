# hello-capabilities-probe (A-5)

Hello 能力位 + 注册唯一 id + 下拉框标识。

## 机制

- 可执行文件自复制为 `bplc-plugin-host`,`--socket` 参数进入 fake-host 模式。
- fake host 像真实 host 一样按清单声明生成 Hello 第 5 字段能力位
  (`has_parser` bit0 / `subscribe_msdu_info` bit1 / `provides_windows` bit2);
  清单带 `legacy_hello:true` 时只发 4 字段 Hello(旧版 host)。
- 收到 HelloAck 后把第 3 字段(注册唯一 id)写进插件目录的 `helloack.txt`,
  供主程序侧断言。
- 三个夹具:
  - `a5-parser`:声明三位能力 → 注册,归属 = 注册 id(`a5-parser`),
    HelloAck 回 id,下拉框条目显示插件自己的 display_name,选择数据为
    `a5_parser@a5-parser`;
  - `a5-panel`:不声明能力(js_topo 情形) → ready 但不注册,HelloAck 回空;
  - `a5-legacy`:清单声明 `has_parser` 但只发 4 字段 Hello → 能力位按 0
    对待,ready 但不注册,HelloAck 回空(证明 manager 只信线上的值,
    且旧版 host 兼容)。

## 运行

```bash
./build.sh
./hello_capabilities_probe
```

预期 `RESULT: ALL PASS (0 failures)`,exit 0。
旧代码跑本探针:三者都注册且归属 = protocol_id,面板/旧版断言 FAIL;
且 HelloAck 无第 3 字段,helloack.txt 断言 FAIL。
必须以 ASan+UBSan 构建运行(build.sh 已加)。
