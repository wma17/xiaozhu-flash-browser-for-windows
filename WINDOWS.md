# 小竹Flash浏览器 Windows 版

这个目录已经保留 macOS 版的主功能，并加入 Windows 打包入口：

- 多档案、多开、窗口网格、账号中心、便签、任务、截图、主题系统都沿用同一套 Electron 渲染端代码。
- Windows 使用 `app/plugins/pepflashplayer64_24_0_0_186.dll` 作为 PPAPI Flash 插件。
- Windows 变速使用 `app/ppapi_speed_shim_win.c` 编译出的 `PepperFlashPlayerSpeed.dll`。它会代理 PPAPI Flash，并尝试加速 PPAPI 时间、PPAPI 调度、`GetTickCount*`、`QueryPerformanceCounter`、`timeGetTime`、`Sleep/SleepEx`。
- Electron 必须使用 12 以前的版本。Electron 12 / Chromium 89 已移除 Pepper Flash 支持。

## 准备

1. 安装 Visual Studio Build Tools，选择 C++ build tools。
2. 打开 `x64 Native Tools Command Prompt for VS` 或能找到 `cl.exe` 的 PowerShell。
3. 把 Windows x64 PPAPI Flash DLL 放到：

```text
app\plugins\pepflashplayer64_24_0_0_186.dll
```

如果你有不同版本的 PPAPI Flash，可以继续用这个文件名放入；运行时版本号可用环境变量覆盖：

```powershell
$env:XZFLASH_PLUGIN_VERSION="32.0.0.465"
```

## 构建

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build-speed-shim-windows.ps1
powershell -ExecutionPolicy Bypass -File scripts\build-windows.ps1
```

构建输出：

```text
dist\XiaozhuFlashBrowser-Windows-v1.5.1\
dist\XiaozhuFlashBrowser-Windows-v1.5.1-portable.zip
```

运行：

```powershell
dist\XiaozhuFlashBrowser-Windows-v1.5.1\XiaozhuFlashBrowser.exe
```

## 常用启动参数

```powershell
XiaozhuFlashBrowser.exe --xz-no-speed-mode
XiaozhuFlashBrowser.exe --xz-speed-mode
XiaozhuFlashBrowser.exe https://www.4399.com/
```

`--xz-no-speed-mode` 会强制使用原始 Flash DLL。`--xz-speed-mode` 会在 `PepperFlashPlayerSpeed.dll` 存在时强制走变速代理。

## 验证清单

1. 打开 4399 或你的弹弹堂入口，确认 Flash 内容能加载。
2. 点速度菜单，先用 `1.1x` 测第 6 档，再逐步测 `1.25x`、`1.5x`。
3. 建两个档案，分别登录不同账号，确认 Cookie 和 localStorage 隔离。
4. 从账号中心批量打开账号，再使用窗口网格排列。
5. 切换每个主题，确认预览、徽章、吉祥物和自定义主题仍然可用。
6. 若速度不生效，检查诊断文件：

```powershell
Get-Content "$env:TEMP\xzflash-speed-diag-user.json"
```

## 已知边界

- 旧 Unity Web Player / NPAPI 游戏仍然不能在 Chromium/Electron PPAPI 内核里直接运行。
- Windows 变速比 macOS 版更接近传统 Windows 游戏加速器做法，但仍建议逐档低倍率测试。不同 Flash 游戏可能依赖不同时间源。
- Adobe Flash 和 Electron 运行时不放入仓库；脚本会在本机打包时复制或下载。
