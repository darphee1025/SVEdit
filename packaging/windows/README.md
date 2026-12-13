# Windows x64 ZIP

在 Windows 上使用 Qt 6.8.3 MinGW 64 位套件、配套 MinGW 13.1、CMake 3.31 和 Ninja。将各自的 bin 目录放在 PATH 前部，确保 g++、strip 和 windeployqt 来自同一套工具链。源码和构建目录建议使用较短路径。无需安装 Ghostty。

```powershell
$env:CMAKE_PREFIX_PATH = 'C:\Qt\6.8.3\mingw_64'
powershell -NoProfile -File packaging\windows\build_app.ps1 -Version dev -Jobs 4
```

脚本使用独立的 build-win 目录，配置 Release 并关闭依赖 Unix 的测试目标。从空临时目录部署运行库和随包资源，解压到含中文和空格的新目录，将 PATH 限制为 Windows 系统目录，启动编辑器并检查截图和恢复目录。通过后将 ZIP 和 SHA-256 写到 dist。可单独运行 verify_bundle.ps1 并传入 ZIP 路径。脚本不签名、不推送也不生成 tag。

正式发布前在普通用户桌面执行验收指南 AT-WIN，确认许可证、签名和目标系统兼容性。当前 Windows 版仅有独立终端。Qt5 基线与其他平台的构建仍按仓库要求执行。
