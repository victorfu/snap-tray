; SnapTray NSIS Installer Script
; Creates a Windows installer with Start Menu and Desktop shortcuts

!include "version.nsh"
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "${STAGING_DIR}\..\uninstall-files.nsh"
!include "payload-ownership.nsh"

; Installer attributes
Name "${APP_NAME}"
OutFile "${OUTPUT_DIR}\${APP_NAME}-${VERSION}-Setup.exe"
; Keep the historical machine-wide install root so upgrades replace
; existing direct-download installs instead of side-by-side installing.
InstallDir "$PROGRAMFILES\${APP_NAME}"
InstallDirRegKey HKLM "Software\${APP_NAME}" "InstallDir"
RequestExecutionLevel admin

; Version information
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${APP_NAME}"
VIAddVersionKey "CompanyName" "Victor Fu"
VIAddVersionKey "LegalCopyright" "Copyright (c) 2026 Victor Fu. MIT License."
VIAddVersionKey "FileDescription" "${APP_NAME} Screenshot Utility"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"

; Modern UI settings
!define MUI_ABORTWARNING
!define MUI_ICON "${PROJECT_ROOT}\resources\icons\snaptray.ico"
!define MUI_UNICON "${PROJECT_ROOT}\resources\icons\snaptray.ico"

; Pages
!define MUI_WELCOMEPAGE_TEXT "$(FirewallNotice)"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "${PROJECT_ROOT}\packaging\windows\license.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_NAME}.exe"
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

; Languages
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "TradChinese"

!include /CHARSET=UTF8 "${PROJECT_ROOT}\packaging\windows\firewall-notice.nsh"

; Earlier releases created the shortcuts in the installing user's own folders
; instead of the all-users ones. Best effort: a leftover that cannot be removed
; must not fail setup or uninstall.
!macro RemovePerUserShortcut prefix root kind path
    StrCpy $ownedRoot "${root}"
    StrCpy $ownedKind "${kind}"
    StrCpy $ownedPath "${path}"
    Call ${prefix}RemoveOwnedEntry
    ClearErrors
!macroend

!macro RemovePerUserShortcuts prefix
    SetShellVarContext current
    !insertmacro RemovePerUserShortcut "${prefix}" "$SMPROGRAMS" F "${APP_NAME}\${APP_NAME}.lnk"
    !insertmacro RemovePerUserShortcut "${prefix}" "$SMPROGRAMS" F "${APP_NAME}\Uninstall.lnk"
    !insertmacro RemovePerUserShortcut "${prefix}" "$SMPROGRAMS" D "${APP_NAME}"
    !insertmacro RemovePerUserShortcut "${prefix}" "$DESKTOP" F "${APP_NAME}.lnk"
!macroend

; Installation section
Section "Install"
    !insertmacro LockPayload
    CreateDirectory "$INSTDIR"

    ; Only run the prerequisite packaged at build time. Never execute
    ; a pre-existing file in the destination directory.
    !if /FileExists "${STAGING_DIR}\vc_redist.x64.exe"
        InitPluginsDir
        File /oname=$PLUGINSDIR\vc_redist.x64.exe "${STAGING_DIR}\vc_redist.x64.exe"
        ClearErrors
        ExecWait '"$PLUGINSDIR\vc_redist.x64.exe" /install /quiet /norestart' $0
        ${If} ${Errors}
            Abort "Could not start the Visual C++ runtime installer."
        ${ElseIf} $0 == 3010
            SetRebootFlag true
        ${ElseIf} $0 != 0
        ${AndIf} $0 != 1638 ; another version is already installed
            Abort "Visual C++ runtime installation failed ($0)."
        ${EndIf}
    !endif

    ; Close any running instance before overwriting files
    nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /F /IM ${APP_NAME}.exe'

    SetOutPath "$INSTDIR"

    Call RemoveObsoletePayload

    ; Copy all files from staging directory
    ClearErrors
    File /r "${STAGING_DIR}\*.*"

    ${If} ${Errors}
        Abort "Could not install every package file. Close SnapTray and retry setup."
    ${EndIf}
    Call UpdatePayloadOwnership

    ; Allow inbound connections to SnapTray on private networks, for Device Sync
    ; (off by default). The rule is for the program, not for a port. Replace
    ; any rule an earlier install left so its program path is current.
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="${APP_NAME} Device Sync"'
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall add rule name="${APP_NAME} Device Sync" dir=in action=allow program="$INSTDIR\${APP_NAME}.exe" profile=private enable=yes'

    !insertmacro RemovePerUserShortcuts ""
    SetShellVarContext all
    ; Create Start Menu shortcuts
    CreateDirectory "$SMPROGRAMS\${APP_NAME}"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\${APP_NAME}.lnk" "$INSTDIR\${APP_NAME}.exe"
    CreateShortcut "$SMPROGRAMS\${APP_NAME}\Uninstall.lnk" "$INSTDIR\uninstall.exe"

    ; Create Desktop shortcut
    CreateShortcut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_NAME}.exe"

    ; Write registry keys
    WriteRegStr HKLM "Software\${APP_NAME}" "InstallDir" "$INSTDIR"
    WriteRegStr HKLM "Software\${APP_NAME}" "Version" "${VERSION}"

    ; Add/Remove Programs entry
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "UninstallString" '"$INSTDIR\uninstall.exe"'
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "DisplayIcon" "$INSTDIR\${APP_NAME}.exe"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "Publisher" "Victor Fu"
    WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                     "DisplayVersion" "${VERSION}"
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                      "NoModify" 1
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                      "NoRepair" 1

    ; Calculate installed size
    ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
    IntFmt $0 "0x%08X" $0
    WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}" \
                      "EstimatedSize" "$0"

SectionEnd

; Uninstaller section
Section "Uninstall"
    !insertmacro LockPayload
    ; A copied or stale uninstaller has no ownership of this installation.
    !insertmacro MatchRegisteredRoot "${CURRENT_KEY}" $0
    ReadRegStr $1 HKLM "${PAYLOAD_KEY}" "Active"
    StrCmp $0 1 0 invalid_owner
    StrCmp $1 "${PAYLOAD_ID}" valid_owner
    ; Setup may have replaced the executable just before registry activation.
    ReadRegStr $1 HKLM "${PAYLOAD_KEY}" "Prepared"
    StrCmp $1 "${PAYLOAD_ID}" valid_owner
    invalid_owner:
        Abort "This uninstaller does not match the registered installation."
    valid_owner:
    SetOutPath "$TEMP"
    ; Kill running process
    nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /F /IM ${APP_NAME}.exe'

    ; Remove files and directories
    StrCpy $ownedRoot "$INSTDIR"
    !insertmacro ForEachPayloadEntry UninstallEntry

    !insertmacro RemovePerUserShortcuts "un."
    SetShellVarContext all
    ; Remove Start Menu items
    StrCpy $ownedRoot "$SMPROGRAMS"
    !insertmacro UninstallEntry link F "${APP_NAME}\${APP_NAME}.lnk"
    !insertmacro UninstallEntry link F "${APP_NAME}\Uninstall.lnk"
    !insertmacro UninstallEntry folder D "${APP_NAME}"

    ; Remove Desktop shortcut
    StrCpy $ownedRoot "$DESKTOP"
    !insertmacro UninstallEntry desktop F "${APP_NAME}.lnk"

    ; Keep the installed uninstaller available until all retryable file
    ; removals have succeeded. An empty install folder is best-effort.
    StrCpy $ownedRoot "$INSTDIR"
    !insertmacro UninstallEntry self F "uninstall.exe"
    StrCpy $ownedKind "D"
    StrCpy $ownedPath ""
    Call un.RemoveOwnedEntry

    ; Remove registry keys
    DeleteRegKey HKLM "Software\${APP_NAME}"
    DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APP_NAME}"

    ; Remove the Device Sync firewall rule
    nsExec::ExecToLog '"$SYSDIR\netsh.exe" advfirewall firewall delete rule name="${APP_NAME} Device Sync"'

    ; Remove startup entry if present
    DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "${APP_NAME}"
SectionEnd
