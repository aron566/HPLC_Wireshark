# toolbar-serial-probe

工具栏/菜单栏彩色多色字体图标(`src/app/toolbaricons.*`,Material Icons 子集字体
分层叠色)、串口拔插差集/防抖纯逻辑(`src/app/serialwatch.h`)与主题控件面
(`src/app/app_theme.cpp` 深浅 QSS 与 Qlementine 深/浅主题)的回归探针。

覆盖分三档,勿混读:

- 真实对象:36 个枚举图标渲染非空且至少两色、禁用转灰降透明、暂停 On 态
  与 Off 不同、QIcon 多倍图;串口快照规范化/差集(增删带描述)与防抖
  状态机假快照(基线不报、单次变化不报、连续两次一致才报、抖动回退、
  描述变化不报、同报增删、重置基线);MCP 菜单与报文封装动作链真实
  启动器源码(`mcp_launcher.cpp`/`frame_wrap_launcher.cpp`)实例化,
  断言菜单/动作存在且图标非空多色,漏挂即红。
- 复刻渲染:菜单栏六菜单与子菜单、插件面板页签/统计条/报表按钮、市场
  主按钮、表头倒角、分割间隙、菜单下拉、组合弹层、数值框与带菜单按钮
  等控件按真实口径自建自挂,只证深浅主题 QSS 与图标在该类控件上渲染
  正确(含主按钮悬停/按下白字对比与禁用可分辨),不证真实对象挂了
  图标或属性。
- Qlementine 主题:`qlementine-dark`/`qlementine-light` 真实 apply 后断言
  外层为菜单栏图标代理样式、内层类名为 QlementineStyle、
  AutoIconColor::None、全局 QSS 清空、调色板深浅与 Inter 字体随主题、
  主题值经 config 持久化往返,切回深色 QSS 与原字体恢复;通讯设置主题
  下拉五项与中英登记读源码断言(对话框不实例化)。探针运行会在二进制
  同目录写 config.ini(主题值最后恢复为 auto)。
- 源码接线断言:主窗口(`mainwindow.cpp` 五菜单与子菜单动作图标、插件
  页签滚动与类型图标映射)、市场(`market_dialog.cpp` 安装/卸载图标与
  安装主按钮属性)、插件面板(`plugin_panels.cpp` 统计图标与报表按钮
  图标/主按钮属性)不实例化(依赖整套应用与插件引擎),读真实源码断言
  接线行存在,漏挂即红;接线写法变更时同步改断言行。

```sh
QT_ROOT=~/qt/6.11.3/gcc_64 bash build.sh
QT_QPA_PLATFORM=offscreen ./build/toolbar_serial_probe/toolbar_serial_probe
```

不在本探针范围:主窗口/市场对话框/插件面板的真实实例化与交互、真机
拔插、Windows 通知横幅、GNOME 托盘(需真机验证)。
