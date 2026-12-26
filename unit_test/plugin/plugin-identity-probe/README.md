# plugin-identity-probe (1B+2A)

脚本解析器自带窗口告警 + `protocol_id` 可选 / 身份键 = `name`。

## 机制

- 可执行文件自复制为 `bplc-plugin-host`，`--socket` 参数进入 fake-host
  模式，按清单声明发 Hello 能力位；feed/parse 到达落盘供断言。
- 夹具：
  - `id-analysis`：无 `protocol_id`、只声明 `subscribe_msdu_info` →
    以 name 加载收 feed、不注册解析器、不进下拉框、HelloAck 注册 id 空；
  - `id-shared-a` / `id-shared-b`：同 `protocol_id=SHARED_2024` 不同
    name → 两者共存 ready，注册归属唯一（先到先得），parse 按
    protocol_id 落到归属者；按 name 重启 loser 不影响归属；归属者
    停用后旧代理（含探针模式）、直调与精确 parse、激活通知一律
    失败，`is_plugin_protocol` 不被未注册的 loser 骗过；
  - `id-script-nowin`：js 解析器未声明 `provides_windows` → 加载时
    qWarning 明确告警（1B）；
  - `id-script-win`（已声明）与 `id-native-nowin`（native 走宿主渲染）
    不告警。
- 清单层：无 `protocol_id` 接受；`has_parser` 无 `protocol_id` 拒绝；
  旧清单带 `protocol_id` 接受。

## 运行

```bash
./build.sh
./plugin_identity_probe
```

预期 `RESULT: ALL PASS (0 failures)`，exit 0。
旧代码跑本探针：无 `protocol_id` 清单无效、纯分析不加载；同
`protocol_id` 两插件扫描去重只剩一个；脚本解析器无告警。
必须以 ASan+UBSan 构建运行（build.sh 已加）。
