# input-history-probe

过滤/跳转帧号输入框历史记录探针：纯逻辑（上限 10 条、去重移到最新、
空不入栈、草稿保存/恢复、两端停住）+ `HistoryLineEdit` 上下键回显、
两框独立。运行期历史上限 10 条；持久化只存最后一条，启动作种子。

```bash
bash build.sh
./build/input_history_probe/input_history_probe          # 断言
./build/input_history_probe/input_history_probe shot.png # 另存回显形态截图
```

期望：`input_history_probe: OK (32 checks, 0 failures)`，exit 0。
