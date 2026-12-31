# parser-extreme-probe:极值报文崩溃探针

CRC 正确、但逐个字段设置上下极限/非法值的报文,喂四内置解析器
(GW_2022 / GW_2026 / NW_2021 / NW_2026),断言解析不崩溃、不死循环、
字段树深度/节点数有界。

## 方法

- 种子:入库构造帧/实抓帧 7 个(GW2026 OFDMA/TDA、NW2026 UL/trigger/
  SACK、NW 实抓 2 帧),复用 `../frame-probe/` 的 .bin,不复制。
- 变异:逐字节设 `00/FF/7F/80`(前 64B 逐个,其后步长 4)、逐 16 位
  字段设 `0000/FFFF/7FFF/8000`(步长 4B)、截断、扩展、全零/全 FF/
  图案合成体、帧型×版本逐值、确定性伪随机多字段极值(固定种子 LCG)。
- CRC 修复:每例变异后重算 FCH CRC24,再按解析出的 PB 几何重算逐块
  PB CRC24,按块体映射校验一致时重算 MSDU 尾 CRC32 并回写、再修 PB。
  保证深路径拿到 CRC 正确的非法字段帧,而不是在 CRC 门口被拒。
- 断言:例数恒定 11013;`fch_crc_ok` 占比过半且有接受帧/MSDU
  (证明真进了深路径);字段树深度 ≤200、节点 ≤200000。

## 构建与运行

```bash
./build.sh
./build/parser_extreme_probe/parser_extreme_probe ../frame-probe
# RESULT: ALL PASS (11013 checks),运行约数秒
```

已登记 `unit_test/ci/probe_suite.sh` 与
`.github/workflows/protocol-regression.yml`(frames-gw-storage 组),
计数钉 `RESULT: ALL PASS (11013 checks)`;改变异口径须同步计数钉。

## 来源

一次性全量版(54 万例、ASan+UBSan、全链含 TOPO)未发现崩溃;
本探针是其 CI 精简版(确定性种子、秒级时长、解析+字段树)。
