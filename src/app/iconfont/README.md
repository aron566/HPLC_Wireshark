# Material Icons 子集字体

- 上游:Material Icons Regular 1.017(Google material-design-icons 仓库
  `font/MaterialIcons-Regular.ttf`),许可证 Apache-2.0,全文见同目录
  `LICENSE-MaterialIcons.txt`。
- 上游文件 SHA-256:`ef149f08bdd2ff09a4e2c8573476b7b0f3fbb15b623954ade59899e7175bedda`
- 子集文件:`material-icons-subset.ttf`(fontTools subset 生成,仅保留下表
  码点 + .notdef,名称表全保留),SHA-256:
  `6d31ef9b5cabaaf0666ee9512334e9fee44b1c06b60eba0db809f5ff9d7766bc`
- 生成命令:

  ```sh
  python3 -m fontTools.subset MaterialIcons-Regular.ttf \
    --output-file=material-icons-subset.ttf \
    --unicodes=U+E034,U+E037,U+E038,U+E042,U+E047,U+E14D,U+E25B,U+E26B,U+E2C6,U+E2C8,U+E3FA,U+E51E,U+E5CA,U+E627,U+E80D,U+E86C,U+E869,U+E872,U+E87B,U+E887,U+E88E,U+E89E,U+E8B8,U+E8EC,U+E922,U+E9F4,U+EA12,U+EF3D,U+EF3E,U+F06C,U+F114 \
    --layout-features='' --name-IDs='*' \
    --notdef-glyph --notdef-outline --recommended-glyphs
  ```

## 码点表

| 码点 | 字形名 | 用途 |
| --- | --- | --- |
| U+E034 | pause | 暂停双杠 |
| U+E037 | play_arrow | 开始白三角 / 跳转橙三角 |
| U+E038 | play_circle_filled | 开始绿圆 |
| U+E042 | replay | 跳转紫回转箭头 |
| U+E047 | stop | 停止/暂停方块底与白芯 |
| U+E14D | content_copy | 复制 Agent 配置提示词双页 |
| U+E25B | wrap_text | 报文封装折行箭头 |
| U+E26B | bar_chart | 说明页签三柱 |
| U+E2C6 | file_upload | 导出箭头+托盘 |
| U+E2C8 | folder_open | 插件目录文件夹 |
| U+E3FA | lens | 设置轴心 / 拓扑节点圆 / 菜单图标色点 |
| U+E51E | sensors | 捕获菜单信号波 |
| U+E5CA | check | 应用白勾 |
| U+E627 | sync | 更新双弧 |
| U+E80D | share | 拓扑连线与节点 |
| U+E86C | check_circle | 备用(未用) |
| U+E869 | build | 工具菜单扳手 |
| U+E872 | delete | 清空垃圾桶 |
| U+E87B | extension | 插件菜单拼图块 |
| U+E887 | help | 帮助菜单问号圆 |
| U+E88E | info | 关于信息圆 |
| U+E89E | open_in_new | 信道示波器独立展开 |
| U+E8B8 | settings | 设置齿轮 |
| U+E8EC | view_column | 自动列宽三列 |
| U+E922 | timeline | 信道时间轴折线节点 |
| U+E9F4 | hub | 星形布局连线 |
| U+EA12 | storefront | 插件市场店面 |
| U+EF3D | admin_panel_settings | MCP 管理页盾牌齿轮 |
| U+EF3E | analytics | 分析菜单分析图 |
| U+F06C | smart_toy | MCP 菜单机器人 |
| U+F114 | view_sidebar | 显示插件面板侧栏窗 |

绘制逻辑见 `../toolbaricons.cpp`(分层叠色:缩放/偏移/裁剪)。
