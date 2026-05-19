# tggame2640096_0125 静态参考记录

本文件记录对 `tggame2640096_0125.exe` 的静态观察，用来指导小竹 Windows 版功能取舍。没有运行该安装器。

## 基本信息

- 文件名：`tggame2640096_0125.exe`
- SHA256：`24F2A469D5A0D667FDDB9B971A22524C502977E24824B2B33AB868D2199A45A2`
- 签名主体：`Beijing Tangguo Network Technique Co.,Ltd.`
- 安装器名称：糖果游戏浏览器

## 解出的关键文件

安装器内含 ZIP payload，静态解包后主要文件包括：

- `Tango3.exe`
- `bin/TangoWeb.exe`
- `bin/TGClock.dll`
- `bin/config/TGPage5.dll`
- `bin/config/TGRes2.dll`
- `bin/config/TGRes5.dll`
- `bin/config/TGTab5.dll`
- `bin/config/gcustom.ini`
- `bin/config/tgbar2.ini`
- `bin/config/pluginmenu2.ini`
- `bin/config/inittoolbarurls2.txt`
- `bin/SnapShot.exe`

## 对小竹有参考价值的功能

- `TGClock.dll` 字符串与导入信息显示它关注 `GetTickCount`、`QueryPerformanceCounter`、`Sleep` 等 Windows 时间源。小竹的 Windows speed shim 也覆盖这些路径，并额外保留 PPAPI 时间/调度代理。
- `tgbar2.ini` 的状态栏包含自动刷新、缩放、游戏医生、闹钟、清理缓存、截图、静音、后台运行、游戏工具等入口。小竹已保留缩放、医生、截图、静音、档案多开；本次补上了当前标签自动刷新、本地游戏文件打开、当前档案缓存清理。
- `pluginmenu2.ini` 包含记事本、画图、计算器、控制面板等外部工具。小竹暂不直接加系统程序启动入口，避免把浏览器工具菜单变成系统工具箱。
- `inittoolbarurls2.txt` 包含 `tg1234.com`、`tg0123.com`、游戏中心等默认入口。小竹现在会在首次启动时种子化部分游戏站点到收藏库。

## 没有直接复用的内容

- 未复制或依赖糖果的可执行文件/DLL。它们是第三方闭源二进制，不适合作为小竹发布包依赖。
- 未复刻 WKE/MiniBlink 相关实现。小竹仍使用 Electron 11 + PPAPI Flash，因为它和现有 macOS 版本结构最接近。
