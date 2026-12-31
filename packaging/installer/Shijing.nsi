Unicode true
!include "MUI2.nsh"
!include "LogicLib.nsh"
!include "FileFunc.nsh"

!ifndef STAGE
  !define STAGE "..\..\out\setup\stage"
!endif
!ifndef OUTFILE
  !define OUTFILE "..\..\out\setup\Shijing-Setup-0.1.0-x64.exe"
!endif
!ifndef ICON
  !define ICON "..\..\packaging\assets\Shijing.ico"
!endif
!ifndef APP_VERSION
  !define APP_VERSION "0.1.0"
!endif
!ifndef APP_VERSION4
  !define APP_VERSION4 "0.1.0.0"
!endif

!define APP_NAME "拾景"
!define APP_EXE "Shijing.App.exe"
!define APP_PUBLISHER "Shijing"
!define APP_ID "Shijing"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_ID}"

Name "${APP_NAME}"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\Shijing"
InstallDirRegKey HKCU "Software\Shijing" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "拾景 · 本地图片查看器"
ShowInstDetails show
ShowUninstDetails show

VIProductVersion "${APP_VERSION4}"
VIAddVersionKey "ProductName" "拾景"
VIAddVersionKey "FileDescription" "拾景 安装程序"
VIAddVersionKey "FileVersion" "${APP_VERSION4}"
VIAddVersionKey "ProductVersion" "${APP_VERSION4}"
VIAddVersionKey "CompanyName" "Shijing"
VIAddVersionKey "LegalCopyright" "Copyright (C) 2026 Shijing"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_ABORTWARNING
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "运行 拾景"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "SimpChinese"
!insertmacro MUI_LANGUAGE "English"

!macro ADD_OPENWITH EXT
  WriteRegStr HKCU "Software\Classes\${EXT}\OpenWithProgids" "Shijing.Image" ""
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}\SupportedTypes" "${EXT}" ""
!macroend

!macro REMOVE_OPENWITH EXT
  DeleteRegValue HKCU "Software\Classes\${EXT}\OpenWithProgids" "Shijing.Image"
!macroend

Section "拾景主程序（必需）" SEC_APP
  SectionIn RO
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*.*"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortCut "$SMPROGRAMS\拾景.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\Shijing.ico" 0
  CreateShortCut "$SMPROGRAMS\卸载 拾景.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Shijing.ico" 0
  WriteRegStr HKCU "Software\Shijing" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "Software\Shijing" "Version" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "拾景"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\Shijing.ico,0"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "EstimatedSize" 62000
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}" "" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}" "Path" "$INSTDIR"
SectionEnd

Section /o "创建桌面快捷方式" SEC_DESKTOP
  CreateShortCut "$DESKTOP\拾景.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\Shijing.ico" 0
SectionEnd

Section "将拾景加入图片“打开方式”（不更改默认应用）" SEC_ASSOC
  WriteRegStr HKCU "Software\Classes\Shijing.Image" "" "拾景 图片"
  WriteRegStr HKCU "Software\Classes\Shijing.Image" "FriendlyTypeName" "拾景 图片"
  WriteRegStr HKCU "Software\Classes\Shijing.Image\DefaultIcon" "" "$INSTDIR\Shijing.ico,0"
  WriteRegStr HKCU "Software\Classes\Shijing.Image\shell\open" "FriendlyAppName" "拾景"
  WriteRegStr HKCU "Software\Classes\Shijing.Image\shell\open\command" "" '"$INSTDIR\${APP_EXE}" --quick --open "%1"'
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}" "FriendlyAppName" "拾景"
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}\DefaultIcon" "" "$INSTDIR\Shijing.ico,0"
  WriteRegStr HKCU "Software\Classes\Applications\${APP_EXE}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" --quick --open "%1"'
  !insertmacro ADD_OPENWITH ".jpg"
  !insertmacro ADD_OPENWITH ".jpeg"
  !insertmacro ADD_OPENWITH ".jpe"
  !insertmacro ADD_OPENWITH ".jfif"
  !insertmacro ADD_OPENWITH ".png"
  !insertmacro ADD_OPENWITH ".apng"
  !insertmacro ADD_OPENWITH ".bmp"
  !insertmacro ADD_OPENWITH ".dib"
  !insertmacro ADD_OPENWITH ".gif"
  !insertmacro ADD_OPENWITH ".tif"
  !insertmacro ADD_OPENWITH ".tiff"
  !insertmacro ADD_OPENWITH ".ico"
  !insertmacro ADD_OPENWITH ".webp"
  !insertmacro ADD_OPENWITH ".avif"
  !insertmacro ADD_OPENWITH ".heic"
  !insertmacro ADD_OPENWITH ".heif"
  !insertmacro ADD_OPENWITH ".hif"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_APP} "拾景主程序、运行库、开始菜单快捷方式与卸载程序（必需）。"
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_DESKTOP} "在桌面创建“拾景”快捷方式。"
  !insertmacro MUI_DESCRIPTION_TEXT ${SEC_ASSOC} "把拾景加入 JPG/PNG/GIF/WebP/AVIF/HEIF/BMP/TIFF/ICO 等图片的“打开方式”列表；不会修改系统默认图片查看器。"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
  RMDir /r "$INSTDIR"
  Delete "$SMPROGRAMS\拾景.lnk"
  Delete "$SMPROGRAMS\卸载 拾景.lnk"
  Delete "$DESKTOP\拾景.lnk"
  DeleteRegKey HKCU "${UNINST_KEY}"
  DeleteRegKey HKCU "Software\Shijing"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\App Paths\${APP_EXE}"
  DeleteRegKey HKCU "Software\Classes\Shijing.Image"
  DeleteRegKey HKCU "Software\Classes\Applications\${APP_EXE}"
  !insertmacro REMOVE_OPENWITH ".jpg"
  !insertmacro REMOVE_OPENWITH ".jpeg"
  !insertmacro REMOVE_OPENWITH ".jpe"
  !insertmacro REMOVE_OPENWITH ".jfif"
  !insertmacro REMOVE_OPENWITH ".png"
  !insertmacro REMOVE_OPENWITH ".apng"
  !insertmacro REMOVE_OPENWITH ".bmp"
  !insertmacro REMOVE_OPENWITH ".dib"
  !insertmacro REMOVE_OPENWITH ".gif"
  !insertmacro REMOVE_OPENWITH ".tif"
  !insertmacro REMOVE_OPENWITH ".tiff"
  !insertmacro REMOVE_OPENWITH ".ico"
  !insertmacro REMOVE_OPENWITH ".webp"
  !insertmacro REMOVE_OPENWITH ".avif"
  !insertmacro REMOVE_OPENWITH ".heic"
  !insertmacro REMOVE_OPENWITH ".heif"
  !insertmacro REMOVE_OPENWITH ".hif"
SectionEnd
