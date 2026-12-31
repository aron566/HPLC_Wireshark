# 打包与发布

安装包制作、发布与 `update.json` 清单格式的操作手册。工程约定（编码、测试、分支流程等）见根目录
[AGENTS.md](../AGENTS.md)，编码风格见 [CODING_STYLE.md](CODING_STYLE.md)。

三个打包脚本分工，不要混用：

- `scripts/package_linux.sh`：本地 Linux 打包（CI build-linux 亦用它）。
- `scripts/package.sh`：本地 Windows 打包（写死本机 Qt 路径、NSIS，非 Windows 机器跑不了）。
- `scripts/package_ci.sh`：CI 专用 Windows 版。另有 `scripts/package_appimage.sh`（AppImage）。

## Windows 打包发布（安装包制作）

### 需要的工具软件

| 工具 | 用途 | 获取方式 |
|------|------|----------|
| Qt 6.11.3 mingw_64 + MinGW 13.1.0 | 编译(qmake/mingw32-make) | Qt 在线安装器 |
| `windeployqt`(Qt 自带) | 收集 Qt 运行库 DLL 到 release/ | 随 Qt 安装,`<Qt>\6.11.3\mingw_64\bin\windeployqt.exe` |
| NSIS 3.x | 安装包制作 | <https://nsis.sourceforge.io/Download>(便携 zip 解压到工程 `tools/nsis-3.09/` 即可,免安装) |
| Python 3 + Pillow | 重新生成应用图标(可选) | `pip install pillow` |
| GitHub 账号 + PAT | 发布 release / 上传安装包(仓库需公开才能被免鉴权拉取) | GitHub Settings → Developer settings |

> NSIS 脚本里含中文字符串,文件必须以 **UTF-8 BOM** 编码保存(否则报
> `Bad text encoding`)。脚本本体 `scripts/installer.nsi` 入库;便携 NSIS 解压目录
> `tools/nsis-3.09/` 由 `.gitignore` 的 `tools/nsis*` 规则忽略,无需随仓库提交。

### 打包步骤

```bash
# 1.(可选)重新生成图标:icons/app.ico 与 icons/app.png
python scripts/make_icon.py

# 2.一键打包:全量构建 → windeployqt → NSIS 生成安装包
bash scripts/package.sh 1.3.0
#   产物:dist/BPLC_STA_Monitor_Setup_v1.3.0.exe

# 3.安装包验证(静默安装/升级,免 UAC)
dist/BPLC_STA_Monitor_Setup_v1.3.0.exe /S                 # 静默安装到默认目录
dist/BPLC_STA_Monitor_Setup_v1.3.0.exe /S /D=C:\my\dir    # 静默装到指定目录
"%LOCALAPPDATA%\Programs\BPLC_STA_Monitor\uninstall.exe" /S  # 静默卸载
```

安装器特性:per-user 安装(免 UAC)、升级前自动关闭运行中的程序、覆盖式更新
(旧的 exe/DLL 直接替换)、生成开始菜单/桌面快捷方式与卸载项。

### 发布与更新流程

1. **版本号**:只改 `BPLC_STA_Monitor.pro` 的 `VERSION`(程序版本号唯一来源)。
   `mainwindow.cpp` 的 `kAppVersion` 取自编译宏 `APP_VERSION_STRING`,自动跟随,
   勿硬编码、不要另行修改。
2. `bash scripts/package.sh <新版本>` 得到安装包
3. **推代码 + 建 release**:在 GitHub 仓库建 tag/release(如 `v1.3.0`),
   上传安装包为 release asset
4. **改 `update.json`**(仓库根,提交推送):
   `latest-version` 抬高新版本号,`download-url` 指向 release asset 地址
   (形如 `https://github.com/<owner>/<repo>/releases/download/<tag>/<文件名>.exe`)。
   内置更新器不校验安装包 SHA-256,清单无需(也不应再)带 `sha256` 字段(旧字段会被忽略)。
   - tag 触发的 CI(`.github/workflows/build.yml` 的 `release-manifest` job)会从
     Release 下回全部产物,改好上述两项生成 `update.json`,并对每个 Release asset
     (Windows 安装包/符号包、Linux tar.gz/符号包、`update.json`)生成 `sha256sum` 格式的
     `SHA256SUMS.txt`,两者作为 Release asset 发布(job summary 里也有全文)。
     把这份 `update.json` 原样提交到仓库根即可(CI 不自动推 main)。
   - 手工发布时用同一脚本:
     `python3 scripts/update_json_release.py --version <新版本> --base-url https://github.com/<owner>/<repo>/releases/download/<tag> windows=dist/BPLC_STA_Monitor_Setup_v<新版本>.exe linux=dist/BPLC_STA_Monitor_v<新版本>_linux_x86_64.tar.gz`
     (不给 `--base-url` 时要求现有 `download-url` 已指向同名文件,防止指错包);
     校验和用 `cd dist && sha256sum <各 asset> > SHA256SUMS.txt` 生成并一并上传。
5. 用户端:程序内 `帮助 → 检查更新` → 发现新版本 → 下载安装包 → 运行
   即覆盖安装(自动关闭旧进程,完成后即可用新版本)

## 更新清单格式

`update.json`(放仓库根或发布服务器):

```json
{
  "updates": {
    "windows": {
      "latest-version": "2.6.0",
      "download-url": "https://github.com/aron566/HPLC_Wireshark/releases/download/v2.6.0/BPLC_STA_Monitor_Setup_v2.6.0.exe",
      "changelog": "修复 xxx",
      "mandatory-update": false
    },
    "linux": {
      "latest-version": "2.6.0",
      "download-url": "https://github.com/aron566/HPLC_Wireshark/releases/download/v2.6.0/BPLC_STA_Monitor_v2.6.0_linux_x86_64.tar.gz",
      "changelog": "修复 xxx",
      "mandatory-update": false
    }
  }
}
```

两个平台各一份,`download-url` 的文件名必须与 Release asset 实际文件名逐字一致
(Windows 安装包 `BPLC_STA_Monitor_Setup_v<版本>.exe`,Linux `BPLC_STA_Monitor_v<版本>_linux_x86_64.tar.gz`),
写错即下载 404。

程序发现远端版本高于本地版本即弹窗询问下载;确认后内置下载器直接下载并打开安装包
(不做 SHA-256 校验)。如需核对完整性,到 Release 下载页取 `SHA256SUMS.txt` 后
`sha256sum -c SHA256SUMS.txt --ignore-missing` 手动比对。
