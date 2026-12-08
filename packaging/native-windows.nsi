Unicode true
RequestExecutionLevel user
ManifestDPIAware true
AllowSkipFiles off
SetCompressor /SOLID lzma
Name "OPENiT"
OutFile "${OUTPUT_FILE}"
!define PLACEHOLDER "Openit-choose-install-directory"
InstallDir "${PLACEHOLDER}"
Icon "..\native\icons\openit.ico"
UninstallIcon "..\native\icons\openit.ico"
VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "OPENiT"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "FileVersion" "${APP_VERSION}"
VIAddVersionKey "FileDescription" "OPENiT native desktop installer"
VIAddVersionKey "LegalCopyright" "OPENiT contributors"

!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "x64.nsh"
!include "Win\COM.nsh"
!include "${INVENTORY}"
!define ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\OPENiT Native"
!define OLD_ARP "Software\Microsoft\Windows\CurrentVersion\Uninstall\README Viewer"
!define OLD_PATH "Software\github\README Viewer"
!define PROGID "io.github.readmeviewer.viewer.Document"
!define HANDLER "Software\Classes\${PROGID}"
!define IDENTITY "io.github.readmeviewer.viewer.native"

!define MUI_ICON "..\native\icons\openit.ico"
!define MUI_UNICON "..\native\icons\openit.ico"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\native\Openit.exe"
!define MUI_FINISHPAGE_RUN_NOTCHECKED
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var NativeDir
Var LegacyDir
Var RegisteredLegacyDir
Var Stage
Var Previous

Function .onInit
  ${IfNot} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "This version of OPENiT requires 64-bit Windows." /SD IDOK
    SetErrorLevel 1633
    Abort
  ${EndIf}
  SetRegView 64
  SetShellVarContext current
  ReadRegStr $NativeDir HKCU "${ARP}" "InstallLocation"
  ReadRegStr $RegisteredLegacyDir HKCU "${OLD_PATH}" ""
  ${If} $RegisteredLegacyDir == ""
    ReadRegStr $RegisteredLegacyDir HKCU "${OLD_ARP}" "InstallLocation"
    StrCpy $0 $RegisteredLegacyDir 1
    ${If} $0 == '"'
      StrCpy $RegisteredLegacyDir $RegisteredLegacyDir -1 1
    ${EndIf}
  ${EndIf}

  ; Some v2 releases left the previous installer record behind, even after the
  ; file handler and shortcut moved to the actual custom installation folder.
  ReadRegStr $0 HKCU "${HANDLER}\shell\open\command" ""
  ${GetParent} "$0" $1
  StrCpy $1 $1 "" 1
  ${If} $0 == '"$1\readme-viewer.exe" "%1"'
  ${AndIf} ${FileExists} "$1\readme-viewer.exe"
  ${AndIf} ${FileExists} "$1\uninstall.exe"
    StrCpy $LegacyDir $1
  ${EndIf}
  ${If} $LegacyDir == ""
    StrCpy $0 "$SMPROGRAMS\OPENiT.lnk"
    Call ShortcutTarget
    ${GetParent} "$0" $1
    ${If} $0 == "$1\readme-viewer.exe"
    ${AndIf} ${FileExists} "$0"
    ${AndIf} ${FileExists} "$1\uninstall.exe"
      StrCpy $LegacyDir $1
    ${EndIf}
  ${EndIf}
  ${If} $LegacyDir == ""
  ${AndIf} $RegisteredLegacyDir != ""
  ${AndIf} ${FileExists} "$RegisteredLegacyDir\readme-viewer.exe"
  ${AndIf} ${FileExists} "$RegisteredLegacyDir\uninstall.exe"
    StrCpy $LegacyDir $RegisteredLegacyDir
  ${EndIf}

  ; Keep an explicit NSIS /D= override.
  ${If} $INSTDIR == "${PLACEHOLDER}"
    ${If} $NativeDir != ""
      StrCpy $INSTDIR $NativeDir
    ${ElseIf} $LegacyDir != ""
      StrCpy $INSTDIR $LegacyDir
    ${Else}
      StrCpy $INSTDIR "$LOCALAPPDATA\OPENiT"
    ${EndIf}
  ${EndIf}
FunctionEnd

; Use an exclusive write handle to detect a running copy without closing it.
!macro RequireClosed path
  ${If} ${FileExists} "${path}"
    ${Do}
      System::Call 'kernel32::CreateFileW(w "${path}", i 0x40000000, i 0, p 0, i 3, i 0x80, p 0)p.r0'
      ${If} $0 P<> -1
        System::Call 'kernel32::CloseHandle(p r0)'
        ${ExitDo}
      ${EndIf}
      MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Close OPENiT and choose Retry. Windows could not open ${path} for writing." /SD IDCANCEL IDRETRY +3
      SetErrorLevel 32
      Abort
    ${Loop}
  ${EndIf}
!macroend

; Read a shell link without invoking its target. Input and result are $0.
!macro ShortcutTargetFunction prefix
Function ${prefix}ShortcutTarget
  Push $1
  Push $2
  Push $3
  StrCpy $3 $0
  StrCpy $0 ""
  ${If} ${FileExists} "$3"
    !insertmacro ComHlpr_CreateInProcInstance ${CLSID_ShellLink} ${IID_IShellLink} r1 ""
    ${If} $1 P<> 0
      ${IUnknown::QueryInterface} $1 '("${IID_IPersistFile}",.r2)'
      ${If} $2 P<> 0
        ${IPersistFile::Load} $2 '("$3",0).r3'
        ${If} $3 = 0
          ${IShellLink::GetPath} $1 '(.r0,${NSIS_MAX_STRLEN},0,4)'
        ${EndIf}
        ${IUnknown::Release} $2 ""
      ${EndIf}
      ${IUnknown::Release} $1 ""
    ${EndIf}
  ${EndIf}
  Pop $3
  Pop $2
  Pop $1
FunctionEnd
!macroend
!insertmacro ShortcutTargetFunction ""
!insertmacro ShortcutTargetFunction "un."

!macro CleanShortcut prefix path target
  StrCpy $0 "${path}"
  Call ${prefix}ShortcutTarget
  ${If} $0 == "${target}"
    Delete "${path}"
  ${EndIf}
!macroend

!macro VisitExtensions callback
  ; v2 used the same ProgID for all of these. Keep existing user defaults.
  !define /redef extlist "md markdown mdown mdwn mkd txt json jsonc json5 jsonl ndjson ini conf cfg cnf properties toml yaml yml xml xaml html htm xhtml svg css scss less js mjs cjs jsx ts mts cts tsx dart java kt kts go rs py pyw pyi c h cpp cc cxx hpp hh hxx cs php rb sh bash zsh ps1 psd1 psm1 bat cmd lua sql swift scala groovy gradle ex exs hs jl proto vue svelte graphql gql diff patch pdf docx docm xlsx xlsm csv tsv"
  !searchreplace extensionCommands "${extlist}" " " "$\n!insertmacro ${callback} "
  !tempfile extensionFile
  !appendfile "${extensionFile}" "!insertmacro ${callback} ${extensionCommands}$\n"
  !include "${extensionFile}"
  !delfile "${extensionFile}"
  !undef extensionFile
  !undef extensionCommands
!macroend
!macro RegisterExtension ext
  WriteRegStr HKCU "Software\Classes\.${ext}\OpenWithProgids" "${PROGID}" ""
!macroend
!macro UnregisterExtension ext
  DeleteRegValue HKCU "Software\Classes\.${ext}\OpenWithProgids" "${PROGID}"
  DeleteRegKey /ifempty HKCU "Software\Classes\.${ext}\OpenWithProgids"
  DeleteRegKey /ifempty HKCU "Software\Classes\.${ext}"
!macroend

; Iterate the previous tree using its own inventory. Preserve files added inside
; the installed folder, including files inside plugin or license subdirectories.
; A conflicting user file stays in the backup. Never descend into a junction.
; $0 holds the directory relative to the previous/new runtime.
Function RestoreUserFiles
  Push $1
  Push $2
  Push $3
  Push $4
  Push $5
  FindFirst $1 $2 "$Previous\$0*"
  ${While} $2 != ""
    ${If} $2 != "."
    ${AndIf} $2 != ".."
      StrCpy $3 "$0$2"
      ${If} $3 != "openit-install.ini"
        System::Call 'kernel32::GetFileAttributesW(w "$Previous\$3")i.r4'
        IntOp $5 $4 & 0x400
        IntOp $4 $4 & 0x10
        ${If} $4 != 0
        ${AndIf} $5 = 0
          Push $0
          StrCpy $0 "$3\"
          Call RestoreUserFiles
          Pop $0
          RMDir "$Previous\$3"
        ${Else}
          ReadINIStr $4 "$Previous\openit-install.ini" "Owned" "$3"
          ${If} $4 = 1
          ${OrIf} $3 == "uninstall.exe"
            Delete "$Previous\$3"
          ${ElseIfNot} ${FileExists} "$INSTDIR\native\$3"
            CreateDirectory "$INSTDIR\native\$0"
            Rename "$Previous\$3" "$INSTDIR\native\$3"
          ${EndIf}
        ${EndIf}
      ${EndIf}
    ${EndIf}
    FindNext $1 $2
  ${EndWhile}
  FindClose $1
  Pop $5
  Pop $4
  Pop $3
  Pop $2
  Pop $1
FunctionEnd

Section "OPENiT"
  SetShellVarContext current
  !insertmacro RequireClosed "$INSTDIR\native\Openit.exe"
  ${If} $LegacyDir != ""
  ${AndIf} $LegacyDir == $INSTDIR
    !insertmacro RequireClosed "$INSTDIR\readme-viewer.exe"
  ${EndIf}
  ${If} ${FileExists} "$INSTDIR\native\*.*"
    ReadINIStr $0 "$INSTDIR\native\openit-install.ini" "OPENiT" "id"
    ${If} $0 != "${IDENTITY}"
      MessageBox MB_ICONSTOP|MB_OK "The native subfolder already belongs to another application. Choose another installation folder." /SD IDOK
      SetErrorLevel 183
      Abort
    ${EndIf}
  ${EndIf}
  CreateDirectory "$INSTDIR"
  ClearErrors
  GetTempFileName $Stage "$INSTDIR"
  IfErrors installError
  Delete "$Stage"
  SetOutPath "$Stage"
  File /r "${PAYLOAD_DIR}\*"
  WriteINIStr "$Stage\openit-install.ini" "OPENiT" "id" "${IDENTITY}"
  !insertmacro RecordOwnedFiles "$Stage"
  WriteUninstaller "$Stage\uninstall.exe"
  IfErrors installError
  SetOutPath "$INSTDIR"

  ${If} ${FileExists} "$INSTDIR\native\*.*"
    GetTempFileName $Previous "$INSTDIR"
    IfErrors installError
    Delete "$Previous"
    Rename "$INSTDIR\native" "$Previous"
    IfErrors installError
  ${EndIf}
  ClearErrors
  Rename "$Stage" "$INSTDIR\native"
  ${If} ${Errors}
    ${If} $Previous != ""
      Rename "$Previous" "$INSTDIR\native"
    ${EndIf}
    Goto installError
  ${EndIf}
  StrCpy $Stage ""
  ${If} $Previous != ""
    StrCpy $0 ""
    Call RestoreUserFiles
    Delete "$Previous\openit-install.ini"
    RMDir "$Previous"
  ${EndIf}

  WriteRegStr HKCU "${ARP}" "DisplayName" "OPENiT"
  WriteRegStr HKCU "${ARP}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${ARP}" "Publisher" "Amir3M"
  WriteRegStr HKCU "${ARP}" "DisplayIcon" '"$INSTDIR\native\Openit.exe",0'
  WriteRegStr HKCU "${ARP}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${ARP}" "UninstallString" '"$INSTDIR\native\uninstall.exe"'
  WriteRegStr HKCU "${ARP}" "QuietUninstallString" '"$INSTDIR\native\uninstall.exe" /S'
  WriteRegStr HKCU "${ARP}" "URLInfoAbout" "https://github.com/Amir3M/OPENiT"
  WriteRegDWORD HKCU "${ARP}" "NoModify" 1
  WriteRegDWORD HKCU "${ARP}" "NoRepair" 1
  WriteRegDWORD HKCU "${ARP}" "EstimatedSize" ${INSTALLED_KB}
  WriteRegStr HKCU "${HANDLER}" "" "OPENiT"
  WriteRegStr HKCU "${HANDLER}\DefaultIcon" "" '"$INSTDIR\native\Openit.exe",0'
  WriteRegStr HKCU "${HANDLER}\shell\open\command" "" '"$INSTDIR\native\Openit.exe" "%1"'
  !insertmacro VisitExtensions RegisterExtension
  System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ${If} $LegacyDir != ""
  ${AndIf} $LegacyDir == $INSTDIR
    StrCpy $0 "$DESKTOP\OPENiT.lnk"
    Call ShortcutTarget
    ${If} $0 == "$INSTDIR\readme-viewer.exe"
      CreateShortcut "$DESKTOP\OPENiT.lnk" "$INSTDIR\native\Openit.exe"
    ${EndIf}
    !insertmacro CleanShortcut "" "$SMPROGRAMS\README Viewer.lnk" "$INSTDIR\readme-viewer.exe"
    StrCpy $0 "$DESKTOP\README Viewer.lnk"
    Call ShortcutTarget
    ${If} $0 == "$INSTDIR\readme-viewer.exe"
      Delete "$DESKTOP\README Viewer.lnk"
      CreateShortcut "$DESKTOP\OPENiT.lnk" "$INSTDIR\native\Openit.exe"
    ${EndIf}
    Delete "$INSTDIR\readme-viewer.exe"
    Delete "$INSTDIR\uninstall.exe"
    ReadRegStr $0 HKCU "${OLD_ARP}" "UninstallString"
    ${If} $0 == '"$INSTDIR\uninstall.exe"'
      DeleteRegKey HKCU "${OLD_ARP}"
    ${EndIf}
    ${If} $RegisteredLegacyDir == $INSTDIR
      DeleteRegKey HKCU "${OLD_PATH}"
    ${EndIf}
  ${EndIf}
  CreateShortcut "$SMPROGRAMS\OPENiT.lnk" "$INSTDIR\native\Openit.exe"
  Goto done
installError:
  SetOutPath "$TEMP"
  ${If} $Stage != ""
    !insertmacro RemoveRuntime "$Stage"
  ${EndIf}
  MessageBox MB_ICONSTOP|MB_OK "Could not install OPENiT in the selected folder." /SD IDOK
  SetErrorLevel 1603
  Abort
done:
SectionEnd

Function un.onInit
  SetRegView 64
  SetShellVarContext current
  ReadINIStr $0 "$INSTDIR\openit-install.ini" "OPENiT" "id"
  ${If} $0 != "${IDENTITY}"
    SetErrorLevel 1605
    Abort
  ${EndIf}
FunctionEnd

Section "Uninstall"
  !insertmacro RequireClosed "$INSTDIR\Openit.exe"
  ${GetParent} "$INSTDIR" $NativeDir
  ReadRegStr $0 HKCU "${ARP}" "InstallLocation"
  ${If} $0 == $NativeDir
    DeleteRegKey HKCU "${ARP}"
  ${EndIf}
  ReadRegStr $0 HKCU "${HANDLER}\shell\open\command" ""
  ${If} $0 == '"$INSTDIR\Openit.exe" "%1"'
    !insertmacro VisitExtensions UnregisterExtension
    DeleteRegKey HKCU "${HANDLER}"
    System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
  ${EndIf}
  !insertmacro CleanShortcut "un." "$SMPROGRAMS\OPENiT.lnk" "$INSTDIR\Openit.exe"
  !insertmacro CleanShortcut "un." "$DESKTOP\OPENiT.lnk" "$INSTDIR\Openit.exe"
  SetOutPath "$TEMP"
  !insertmacro RemoveRuntime "$INSTDIR"
  ${If} ${FileExists} "$INSTDIR\*.*"
    ; Keep this directory recognizable on a subsequent install when user
    ; documents prevented its removal. Its payload has been uninstalled.
    WriteINIStr "$INSTDIR\openit-install.ini" "OPENiT" "id" "${IDENTITY}"
  ${EndIf}
  RMDir "$NativeDir"
SectionEnd
