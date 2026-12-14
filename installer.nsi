; Builds build/CloudStinger2Battery-Setup.exe. Run through build.sh.
; Installs for the current user only, so it never asks for administrator rights.

Unicode true
ManifestDPIAware true
RequestExecutionLevel user
SetCompressor /SOLID lzma

!include MUI2.nsh
!include LogicLib.nsh

!define NAME "Cloud Stinger 2 Battery"
!define EXE "CloudStinger2Battery.exe"
!define VERSION "1.0.0"
!define PUBLISHER "Daniel Boboc"
!define RUN_KEY "Software\Microsoft\Windows\CurrentVersion\Run"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\CloudStinger2Battery"

Name "${NAME}"
OutFile "build/CloudStinger2Battery-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
InstallDirRegKey HKCU "${UNINSTALL_KEY}" "InstallLocation"
BrandingText " "

VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${NAME}"
VIAddVersionKey "FileDescription" "${NAME} Setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "CompanyName" "${PUBLISHER}"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 ${PUBLISHER}. Free under the MIT License."

!define MUI_ICON "src/app.ico"
!define MUI_UNICON "src/app.ico"
!define MUI_ABORTWARNING
!define MUI_WELCOMEFINISHPAGE_BITMAP "src/setup-side.bmp"
!define MUI_COMPONENTSPAGE_SMALLDESC
!define MUI_COMPONENTSPAGE_TEXT_TOP "Tick what you want, then click Next. You can change all of this later."
!define MUI_COMPONENTSPAGE_TEXT_COMPLIST "Options:"
!define MUI_FINISHPAGE_TITLE "${NAME} is installed"
!define MUI_FINISHPAGE_TEXT "Look for its icon next to the clock. If you don't see it, click the small arrow there and drag the icon onto the taskbar.$\r$\n$\r$\nYou can also find it in the Start menu."
!define MUI_FINISHPAGE_RUN "$INSTDIR\${EXE}"
!define MUI_FINISHPAGE_RUN_TEXT "Open ${NAME} now"

!define MUI_PAGE_HEADER_TEXT "Options"
!define MUI_PAGE_HEADER_SUBTEXT "Choose how ${NAME} should be set up."
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "${NAME}" SecApp
    SectionIn RO

    ; Close a running copy first, otherwise its exe cannot be replaced.
    InitPluginsDir
    File "/oname=$PLUGINSDIR\${EXE}" "build/${EXE}"
    ExecWait '"$PLUGINSDIR\${EXE}" --quit'

    SetOutPath "$INSTDIR"
    File "build/${EXE}"
    File "build/LICENSE.txt"
    WriteUninstaller "$INSTDIR\Uninstall.exe"
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\${EXE}"

    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayName" "${NAME}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "Publisher" "${PUBLISHER}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "DisplayIcon" "$INSTDIR\${EXE}"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "${UNINSTALL_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKCU "${UNINSTALL_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "EstimatedSize" 200
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKCU "${UNINSTALL_KEY}" "NoRepair" 1

    ; The sections below bring these back when they are ticked.
    DeleteRegValue HKCU "${RUN_KEY}" "CloudStinger2Battery"
    Delete "$DESKTOP\${NAME}.lnk"
SectionEnd

Section "Start with Windows" SecAutostart
    WriteRegStr HKCU "${RUN_KEY}" "CloudStinger2Battery" '"$INSTDIR\${EXE}" --hidden'
SectionEnd

Section /o "Desktop shortcut" SecDesktop
    CreateShortcut "$DESKTOP\${NAME}.lnk" "$INSTDIR\${EXE}"
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${SecApp} "The app and its Start menu entry."
    !insertmacro MUI_DESCRIPTION_TEXT ${SecAutostart} "Start quietly next to the clock when you sign in."
    !insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "Put a shortcut on the desktop."
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function .onInit
    ; When updating, start from the choices already made.
    ReadRegStr $0 HKCU "${UNINSTALL_KEY}" "DisplayName"
    ${If} $0 != ""
        ReadRegStr $0 HKCU "${RUN_KEY}" "CloudStinger2Battery"
        ${If} $0 == ""
            SectionSetFlags ${SecAutostart} 0
        ${EndIf}
        ${If} ${FileExists} "$DESKTOP\${NAME}.lnk"
            SectionSetFlags ${SecDesktop} ${SF_SELECTED}
        ${EndIf}
    ${EndIf}
FunctionEnd

Section "Uninstall"
    ExecWait '"$INSTDIR\${EXE}" --quit'
    Delete "$INSTDIR\${EXE}"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR" ; only succeeds when empty, so files of yours in there are safe
    Delete "$SMPROGRAMS\${NAME}.lnk"
    Delete "$DESKTOP\${NAME}.lnk"
    Delete "$APPDATA\CloudStinger2Battery\settings.ini"
    RMDir "$APPDATA\CloudStinger2Battery"
    DeleteRegValue HKCU "${RUN_KEY}" "CloudStinger2Battery"
    DeleteRegKey HKCU "${UNINSTALL_KEY}"
SectionEnd
