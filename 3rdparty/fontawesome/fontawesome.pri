# Font Awesome 6 Free Solid 子集字体(休眠,暂不启用)
#
# 本文件默认不被任何 .pro/.pri 包含:主程序不链接、不嵌入、不加载本字体,
# 打包产物不含本目录内容。留作后用,启用方法见同目录 README.md:
# 在目标 .pro 里 include 本文件即可把字体与 QSS 用 PNG 嵌入 Qt 资源
# (prefix /fontawesome),码点常量见 fontawesome_icons.h。
# 许可:字体 OFL 1.1、图标 CC BY 4.0,见 LICENSE-FontAwesome.txt。

INCLUDEPATH += $$PWD

HEADERS += $$PWD/fontawesome_icons.h

RESOURCES += $$PWD/fontawesome.qrc
