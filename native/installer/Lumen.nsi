Unicode true
!include "MUI2.nsh"
!include "FileFunc.nsh"

!define APP_NAME "Lumen"
!define APP_DISPLAY "Lumen 流明启动器"
!define APP_VERSION "1.0.0"
!define APP_PUBLISHER "Lumen"
!define APP_EXE "Lumen.exe"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Lumen"
!define RUN_KEY "Software\Microsoft\Windows\CurrentVersion\Run"

Name "${APP_DISPLAY}"
BrandingText "${APP_DISPLAY} ${APP_VERSION}"
OutFile "..\dist\Lumen-Setup-${APP_VERSION}.exe"
InstallDir "$LOCALAPPDATA\Programs\Lumen"
InstallDirRegKey HKCU "Software\Lumen" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
SetCompressorDictSize 32
CRCCheck on

VIProductVersion "1.0.0.0"
VIAddVersionKey /LANG=2052 "ProductName" "${APP_DISPLAY}"
VIAddVersionKey /LANG=2052 "FileDescription" "${APP_DISPLAY} 安装程序"
VIAddVersionKey /LANG=2052 "FileVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=2052 "ProductVersion" "${APP_VERSION}"
VIAddVersionKey /LANG=2052 "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey /LANG=2052 "LegalCopyright" "Lumen"

!define MUI_ICON "..\assets\lumen.ico"
!define MUI_UNICON "..\assets\lumen.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "安装 ${APP_DISPLAY}"
!define MUI_WELCOMEPAGE_TEXT "Lumen 是一个书签、Edge 标签页、VS Code 与 Winc 项目的启动器。$\r$\n$\r$\n界面采用 Pulse Fluent 风格，原生 C++ 实现，支持全局热键 Ctrl+Alt+Space 唤起。$\r$\n$\r$\n将安装到当前用户目录（无需管理员权限）。"
!define MUI_FINISHPAGE_TITLE "安装完成"
!define MUI_FINISHPAGE_TEXT "${APP_DISPLAY} 已安装到你的电脑。$\r$\n$\r$\n按 Ctrl+Alt+Space 可在任意位置唤起；托盘图标右键可退出或切换开机自启。"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "立即运行 Lumen 流明启动器"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

LangString DESC_SecMain ${LANG_SIMPCHINESE} "Lumen 主程序与卸载程序（必需）。"
LangString DESC_SecDesktop ${LANG_SIMPCHINESE} "在桌面创建「Lumen 流明启动器」快捷方式。"
LangString DESC_SecStartup ${LANG_SIMPCHINESE} "登录 Windows 后自动启动 Lumen（之后也可在托盘菜单或外观面板中切换）。"

Section "Lumen 主程序" SecMain
  SectionIn RO
  SetOutPath "$INSTDIR"
  SetOverwrite on
  File "..\build\${APP_EXE}"
  File "..\README.md"
  WriteUninstaller "$INSTDIR\Uninstall.exe"

  CreateDirectory "$SMPROGRAMS\Lumen"
  CreateShortcut "$SMPROGRAMS\Lumen\Lumen 流明启动器.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0 SW_SHOWNORMAL "" "书签 / 标签页 / 项目启动器"
  CreateShortcut "$SMPROGRAMS\Lumen\卸载 Lumen.lnk" "$INSTDIR\Uninstall.exe"

  WriteRegStr HKCU "Software\Lumen" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_DISPLAY}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE},0"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" "$0"

  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\Lumen.exe" "" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\Lumen.exe" "Path" "$INSTDIR"
SectionEnd

Section "创建桌面快捷方式" SecDesktop
  CreateShortcut "$DESKTOP\Lumen 流明启动器.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0 SW_SHOWNORMAL "" "书签 / 标签页 / 项目启动器"
SectionEnd

Section /o "开机自动启动" SecStartup
  WriteRegStr HKCU "${RUN_KEY}" "Lumen" '"$INSTDIR\${APP_EXE}"'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SecMain} $(DESC_SecMain)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} $(DESC_SecDesktop)
  !insertmacro MUI_DESCRIPTION_TEXT ${SecStartup} $(DESC_SecStartup)
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\Lumen\Lumen 流明启动器.lnk"
  Delete "$SMPROGRAMS\Lumen\卸载 Lumen.lnk"
  RMDir "$SMPROGRAMS\Lumen"
  Delete "$DESKTOP\Lumen 流明启动器.lnk"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKCU "Software\Lumen"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\Lumen.exe"
  DeleteRegValue HKCU "${RUN_KEY}" "Lumen"
  MessageBox MB_YESNO|MB_ICONQUESTION "是否同时删除 Lumen 的界面设置与最近记录？（书签备份与收藏夹备份会保留）" /SD IDNO IDNO skip_settings
    Delete "$APPDATA\Lumen\settings.json"
  skip_settings:
SectionEnd
