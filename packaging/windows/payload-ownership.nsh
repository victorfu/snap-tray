; Both ownership and its install root come from the machine registry. A legacy
; installer has no ledger. Never consult a file in the installation directory.
!include "LogicLib.nsh"
!define PAYLOAD_KEY "Software\${APP_NAME}\InstallerPayload"
!define CURRENT_KEY "${PAYLOAD_KEY}\${PAYLOAD_ID}"

; Hold this handle until the install/uninstall process exits. Two setup
; processes must not replace files while the other is retiring its ledger.
!macro LockPayload
    System::Call 'kernel32::CreateMutexW(p 0, i 0, w "Global\${APP_NAME}-InstallerPayload") p.r0 ?e'
    Pop $1
    ${If} $0 = 0
    ${OrIf} $1 = 183 ; ERROR_ALREADY_EXISTS
        Abort "Another setup is running, or the installation lock is unavailable."
    ${EndIf}
!macroend

; Compare the two lexical paths in long form. Opening the directories to
; compare file identities here would also match redirected roots.
!macro MatchRegisteredRoot key result
    ReadRegStr $R6 HKLM "${key}" "Root"
    StrCpy ${result} 0
    ${If} $R6 != ""
        System::Call 'kernel32::GetLongPathNameW(w R6, w .R7, i ${NSIS_MAX_STRLEN}) i.R8'
        System::Call 'kernel32::GetLongPathNameW(w d, w .R6, i ${NSIS_MAX_STRLEN}) i.R9'
        ${If} $R8 > 0
        ${AndIf} $R8 < ${NSIS_MAX_STRLEN}
        ${AndIf} $R9 > 0
        ${AndIf} $R9 < ${NSIS_MAX_STRLEN}
        ${AndIf} $R7 == $R6
            StrCpy ${result} 1
        ${EndIf}
    ${EndIf}
!macroend

Var ownedRoot
Var ownedPath
Var ownedKind

; Open the entry itself without following its final reparse point. Resolve the
; name on that handle before deletion: a junction above it can otherwise send
; a literal, installer-owned relative name outside the registered install root.
; No wildcard expansion or second path-based open occurs during deletion.
!macro DefineRemoveOwnedEntry prefix
Function ${prefix}RemoveOwnedEntry
    ; A truncated NSIS string could name a different file. Reserve room for
    ; the longest namespace prefix (UNC), separator and trailing null.
    StrLen $R0 $ownedRoot
    StrLen $R1 $ownedPath
    IntOp $R0 $R0 + $R1
    IntOp $R0 $R0 + 10
    ${If} $R0 >= ${NSIS_MAX_STRLEN}
        SetErrors
        Return
    ${EndIf}
    StrCpy $R0 "$ownedRoot"
    ${If} $ownedPath != ""
        StrCpy $R0 "$ownedRoot\$ownedPath"
    ${EndIf}
    ; Expand 8.3 names in the lexical path before opening the delete handle.
    ; GetLongPathName leaves junctions in the requested spelling.
    System::Call 'kernel32::GetLongPathNameW(w R0, w .R6, i ${NSIS_MAX_STRLEN}) i.R4 ?e'
    Pop $R3
    ${If} $R4 = 0
        ${If} $R3 = 2
        ${OrIf} $R3 = 3
            ClearErrors
        ${Else}
            SetErrors
        ${EndIf}
        Return
    ${EndIf}
    IntOp $R4 $R4 + 8
    ${If} $R4 >= ${NSIS_MAX_STRLEN}
        SetErrors
        Return
    ${EndIf}
    StrCpy $R1 $R6 2
    ${If} $R1 == "\\"
        StrCpy $R1 $R6 "" 2
        StrCpy $R1 "\\?\UNC\$R1"
    ${Else}
        StrCpy $R1 "\\?\$R6"
    ${EndIf}
    ; DELETE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ, OPEN_EXISTING,
    ; FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT.
    System::Call 'kernel32::CreateFileW(w R0, i 0x10080, i 1, p 0, i 3, i 0x02200000, p 0) p.R2 ?e'
    Pop $R3
    ${If} $R2 = -1
        ${If} $R3 == 2 ; file not found
        ${OrIf} $R3 == 3 ; path not found
            ClearErrors
        ${Else}
            SetErrors
        ${EndIf}
        Return
    ${EndIf}
    System::Call 'kernel32::GetFinalPathNameByHandleW(p R2, w .R3, i ${NSIS_MAX_STRLEN}, i 0) i.R4'
    StrCpy $R5 0
    ${If} $R4 > 0
    ${AndIf} $R4 < ${NSIS_MAX_STRLEN}
        ; A different final name is a redirected entry. Leave it alone.
        StrCpy $R5 1
        ${If} $R3 != $R1
            Goto close_handle
        ${EndIf}
        System::Alloc 52 ; BY_HANDLE_FILE_INFORMATION
        Pop $R3
        System::Call 'kernel32::GetFileInformationByHandle(p R2, p R3) i.R4'
        ${If} $R4 != 0
            System::Call '*$R3(i .R4)'
            IntOp $R4 $R4 & 0x410 ; directory or reparse point
            StrCpy $R6 0
            ${If} $ownedKind == "D"
                StrCpy $R6 16
            ${EndIf}
            ${If} $R4 = $R6
                System::Call 'kernel32::SetFileInformationByHandle(p R2, i 4, *i 1, i 1) i.R5 ?e'
                Pop $R4
                ${If} $ownedKind == "D"
                ${AndIf} $R4 = 145 ; directory still contains user files
                    StrCpy $R5 1
                ${EndIf}
            ${EndIf}
        ${Else}
            StrCpy $R5 0
        ${EndIf}
        System::Free $R3
    ${EndIf}
    close_handle:
    System::Call 'kernel32::CloseHandle(p R2)'
    ${If} $R5 == 0
        SetErrors
    ${Else}
        ClearErrors
    ${EndIf}
FunctionEnd
!macroend

!insertmacro DefineRemoveOwnedEntry ""
!insertmacro DefineRemoveOwnedEntry "un."

!macro RegisterEntry index kind path
    WriteRegStr HKLM "${CURRENT_KEY}\Order" "${index}" "${kind}${path}"
!macroend

; Compare against the new package itself. A failed lookup in mutable state
; must never classify a newly installed file as obsolete.
!macro SkipCurrentEntry index kind path
    StrCmp $3 "${kind}${path}" next
!macroend

Function RemoveObsoletePayload
    ; Clean first: an old file may now need to be a package directory.
    ReadRegStr $0 HKLM "${PAYLOAD_KEY}" "Active"
    !insertmacro MatchRegisteredRoot "${PAYLOAD_KEY}\$0" $1
    ${If} $0 != ""
    ${AndIf} $0 != "${PAYLOAD_ID}"
    ${AndIf} $1 = 1
        ClearErrors
        ReadRegDWORD $5 HKLM "${PAYLOAD_KEY}\$0" "Count"
        IfErrors failed
        StrCpy $ownedRoot "$INSTDIR"
        StrCpy $2 0
        loop:
            IntCmp $2 $5 done
            ClearErrors
            ReadRegStr $3 HKLM "${PAYLOAD_KEY}\$0\Order" "$2"
            IfErrors failed
            !insertmacro ForEachPayloadEntry SkipCurrentEntry
            StrCpy $ownedKind $3 1
            StrCpy $ownedPath $3 "" 1
            Call RemoveOwnedEntry
            IfErrors failed
            next:
            IntOp $2 $2 + 1
            Goto loop
        done:
    ${EndIf}
    Return
    failed:
        Abort "Could not remove a previous package file. Close SnapTray and retry setup."
FunctionEnd

Function UpdatePayloadOwnership
    ; Switch the active ledger only after the payload and complete new list
    ; exist. A retry can still find the previous list after an interrupted copy.
    ReadRegStr $0 HKLM "${PAYLOAD_KEY}" "Active"
    ClearErrors
    !insertmacro ForEachPayloadEntry RegisterEntry
    WriteRegDWORD HKLM "${CURRENT_KEY}" "Count" ${PAYLOAD_COUNT}
    WriteRegStr HKLM "${CURRENT_KEY}" "Root" "$INSTDIR"
    IfErrors failed
    ; WriteUninstaller can fail after opening its output. Prepare it outside
    ; the install folder, then rename a complete, same-volume copy over the
    ; old executable. Locked destinations leave the previous executable intact.
    InitPluginsDir
    ClearErrors
    WriteUninstaller "$PLUGINSDIR\uninstall.exe"
    IfErrors failed
    System::Call 'ole32::CoCreateGuid(g .r1) i.r2'
    StrCmp $2 0 0 failed
    StrCpy $ownedPath ".snaptray-$1.tmp"
    StrCpy $2 "$INSTDIR\$ownedPath"
    ; FAIL_IF_EXISTS | COPY_SYMLINK also rejects dangling destination links.
    System::Call 'kernel32::CopyFileExW(w "$PLUGINSDIR\uninstall.exe", w r2, p 0, p 0, p 0, i 0x801) i.r3'
    StrCmp $3 0 failed
    ClearErrors
    WriteRegStr HKLM "${PAYLOAD_KEY}" "Prepared" "${PAYLOAD_ID}"
    IfErrors remove_temp
    System::Call 'kernel32::MoveFileExW(w r2, w "$INSTDIR\uninstall.exe", i 1) i.r3'
    ${If} $3 = 0
        DeleteRegValue HKLM "${PAYLOAD_KEY}" "Prepared"
        Goto remove_temp
    ${EndIf}
    ClearErrors
    WriteRegStr HKLM "${PAYLOAD_KEY}" "Active" "${PAYLOAD_ID}"
    IfErrors failed
    DeleteRegValue HKLM "${PAYLOAD_KEY}" "Prepared"
    ${If} $0 != ""
    ${AndIf} $0 != "${PAYLOAD_ID}"
        DeleteRegKey HKLM "${PAYLOAD_KEY}\$0"
    ${EndIf}
    Return
    remove_temp:
        StrCpy $ownedRoot "$INSTDIR"
        StrCpy $ownedKind "F"
        Call RemoveOwnedEntry
    failed:
        Abort "Could not install the uninstaller or update the file inventory. Close SnapTray and retry setup."
FunctionEnd

!macro UninstallEntry index kind path
    StrCpy $ownedKind "${kind}"
    StrCpy $ownedPath "${path}"
    Call un.RemoveOwnedEntry
    ${If} ${Errors}
        Abort "Could not remove an installed file. Close SnapTray and retry uninstall."
    ${EndIf}
!macroend
