# Font Awesome 子集字体(休眠,暂不启用)

Font Awesome 6 Free Solid 6.5.2 的子集字体,留作后用。**当前未启用**:
`fontawesome.pri` 不被任何 `.pro`/`.pri` 包含,主程序不链接、不嵌入、
不加载本字体,打包产物不含本目录内容。

- 上游:https://fontawesome.com/(https://github.com/FortAwesome/Font-Awesome)
- 许可:字体文件 SIL Open Font License 1.1,图标设计 CC BY 4.0,
  见同目录 `LICENSE-FontAwesome.txt`。启用并随包分发时须保留署名
  "Font Awesome Free 6.5.2 by @fontawesome - https://fontawesome.com"。
- 子集文件:`fa-solid-subset.ttf`(9 KB,34 个字形 + .notdef,
  fontTools subset 生成,字形轮廓未修改),
  SHA-256:`6bdfcc36646db7d30771108c651adc531888cebdc6ab393affce35124a5a9906`

## 文件

| 文件 | 说明 |
| --- | --- |
| `fontawesome.pri` | 独立接入文件:包含后把字体与 PNG 嵌入 Qt 资源 |
| `fontawesome.qrc` | Qt 资源清单,prefix `/fontawesome` |
| `fontawesome_icons.h` | 图标码点常量(`fontawesome::icon::k*`) |
| `fa-solid-subset.ttf` | Font Awesome 6 Free Solid 6.5.2 子集 |
| `icons/*.png` | QSS 用的 6 个图标(QSS 不支持字体字形,只能用图片) |
| `LICENSE-FontAwesome.txt` | 字体/图标许可(OFL 1.1 + CC BY 4.0) |

## 启用方法

1. 在目标 `.pro`(或其包含的 `.pri`)里加一行,路径按相对位置调整:

   ```qmake
   include($$PWD/3rdparty/fontawesome/fontawesome.pri)
   ```

   包含后字体与 PNG 进入 Qt 资源:`:/fontawesome/fa-solid-subset.ttf`、
   `:/fontawesome/icons/*.png`。不包含则完全不进产物。

2. 运行时加载字体(一次即可)。字体族名不要写死,加载后取返回值:

   ```cpp
   #include <QFontDatabase>
   #include <fontawesome_icons.h>

   QString fontawesome_family() {
       static QString family;
       if (family.isEmpty()) {
           const int id = QFontDatabase::addApplicationFont(
               QString::fromLatin1(fontawesome::kFontResourcePath));
           if (id >= 0)
               family = QFontDatabase::applicationFontFamilies(id).value(0);
       }
       return family;
   }
   ```

3. 用码点常量取字形,例如按钮图标 + 文字:

   ```cpp
   #include <QFont>

   button->setFont(QFont(fontawesome_family()));
   button->setText(QString(QChar(fontawesome::icon::kDownload))
                   + QLatin1Char(' ') + label);
   ```

   注意:控件 setFont 后其全部文字都用图标字体渲染;图标与普通文字
   混排时,普通文字部分需另行处理(如分控件或富文本指定字体)。

4. QSS 里用 PNG 图标:`image: url(:/fontawesome/icons/chevron-down.png);`

## 字体图标码点表

常量名见 `fontawesome_icons.h`,与下表一一对应。

| 码点 | 名称 | 原用途 |
| --- | --- | --- |
| U+F002 | magnifying-glass | 搜索框 |
| U+F007 | user | 作者 |
| U+F00C | check | 选中态 / 勾选(QSS 用 PNG) |
| U+F00D | xmark | 清除 / 关闭 |
| U+F013 | gear | 设置 |
| U+F017 | clock | 更新时间 |
| U+F019 | download | 未安装徽标 |
| U+F021 | arrows-rotate | 重加载 / 刷新 |
| U+F02B | tag | 分类 |
| U+F057 | circle-xmark | 已禁用徽标 |
| U+F058 | circle-check | 状态栏成功 |
| U+F05A | circle-info | 说明标题 |
| U+F062 | arrow-up | 可更新徽标 |
| U+F068 | minus | 最小化 |
| U+F078 | chevron-down | 下拉箭头(QSS 用 PNG) |
| U+F0AB | circle-arrow-down | 安装按钮 |
| U+F0AC | globe | 平台 |
| U+F0B0 | filter | 过滤下拉框前缀 |
| U+F0E8 | sitemap | 拓扑类插件图标 |
| U+F111 | circle | 列表圆点 |
| U+F126 | code-branch | 版本 |
| U+F12E | puzzle-piece | 窗口标题 |
| U+F141 | ellipsis | 更多 |
| U+F1C0 | database | 大小 |
| U+F1DE | sliders | 设置页签 |
| U+F1E6 | plug | 环境变量页签 |
| U+F1F8 | trash | 卸载按钮 |
| U+F21E | heart-pulse | 诊断类插件图标 |
| U+F2F9 | rotate-right | 需重启徽标 |
| U+F35D | up-right-from-square | 打开外部链接 |
| U+F3ED | shield-halved | 校验 |
| U+F518 | book-open | README 页签 |
| U+F542 | diagram-project | 覆盖类插件图标 |
| U+E0E3 | chart-column | 报表类插件图标 |

## 重新生成子集

```sh
python3 -m fontTools.subset fa-solid-900.ttf \
  --output-file=fa-solid-subset.ttf \
  --unicodes=U+E0E3,U+F002,U+F007,U+F00C,U+F00D,U+F013,U+F017,U+F019,U+F021,U+F02B,U+F057,U+F058,U+F05A,U+F062,U+F068,U+F078,U+F0AB,U+F0AC,U+F0B0,U+F0E8,U+F111,U+F126,U+F12E,U+F141,U+F1C0,U+F1DE,U+F1E6,U+F1F8,U+F21E,U+F2F9,U+F35D,U+F3ED,U+F518,U+F542 \
  --layout-features='*' --name-IDs='*' \
  --notdef-glyph --notdef-outline --recommended-glyphs
```

QSS 用的 PNG 由同一子集渲染(64×64,透明底),颜色:
`chevron-down` #7C92A6、`chevron-down-active` #35B3FF、`check` #35B3FF、
`filter` #35B3FF、`search` #5F758A、`xmark` #93A8BB。
增删字形时同步更新码点表、`fontawesome_icons.h` 与本节命令。
