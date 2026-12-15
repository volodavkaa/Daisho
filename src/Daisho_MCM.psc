Scriptname Daisho_MCM extends SKI_ConfigBase

GlobalVariable Property DaishoCarryStyle Auto

Int styleOption
Int keyOption
String[] styles

Event OnConfigInit()
    ModName = "Daisho"
EndEvent

Int Function CurrentStyle()
    Float value = DaishoCarryStyle.GetValue()
    If value == 2.0
        Return 2
    ElseIf value == 1.0
        Return 1
    EndIf
    Return 0
EndFunction

Int Function CurrentKey()
    GlobalVariable binding = Game.GetFormFromFile(0x803, "Daisho.esp") as GlobalVariable
    Float code = binding.GetValue()
    If code < 1 || code > 255 || code != (code as Int)
        GlobalVariable fallback = Game.GetFormFromFile(0x804, "Daisho.esp") as GlobalVariable
        code = fallback.GetValue()
    EndIf
    If code == 0
        Return -1
    EndIf
    Return code as Int
EndFunction

String Function GetCustomControl(Int keyCode)
    If keyCode > 0 && keyCode == CurrentKey()
        Return "Switch hotkey"
    EndIf
    Return ""
EndFunction

Function SetSwitchKey(Int keyCode)
    GlobalVariable binding = Game.GetFormFromFile(0x803, "Daisho.esp") as GlobalVariable
    binding.SetValue(keyCode as Float)
    SetKeyMapOptionValue(keyOption, CurrentKey())
EndFunction

Event OnPageReset(String page)
    styles = new String[3]
    styles[0] = "On hip"
    styles[1] = "On back"
    styles[2] = "On rear belt"
    SetCursorFillMode(TOP_TO_BOTTOM)
    AddHeaderOption("Katana pair")
    styleOption = AddMenuOption("Carry position", styles[CurrentStyle()])
    keyOption = AddKeyMapOption("Switch hotkey", CurrentKey())
EndEvent

Event OnOptionKeyMapChange(Int option, Int keyCode, String conflictControl, String conflictName)
    If option != keyOption
        Return
    EndIf
    Int previous = CurrentKey()
    If keyCode == previous || keyCode <= 1
        SetKeyMapOptionValue(option, previous)
        Return
    EndIf
    If keyCode > 255
        ShowMessage("Please choose a keyboard key. Gamepad controls are set in settings.json.", False, "OK")
        SetKeyMapOptionValue(option, previous)
        Return
    EndIf
    If conflictControl != ""
        String conflict = conflictControl
        If conflictName != ""
            conflict = conflict + " (" + conflictName + ")"
        EndIf
        If !ShowMessage("This key is already used by " + conflict + ". Use it for Daisho too?", True, "Use anyway", "Cancel")
            SetKeyMapOptionValue(option, previous)
            Return
        EndIf
    EndIf
    SetSwitchKey(keyCode)
EndEvent

Event OnOptionMenuOpen(Int option)
    If option == styleOption
        SetMenuDialogOptions(styles)
        SetMenuDialogStartIndex(CurrentStyle())
        SetMenuDialogDefaultIndex(0)
    EndIf
EndEvent

Event OnOptionMenuAccept(Int option, Int index)
    If option == styleOption && index >= 0 && index < styles.Length
        DaishoCarryStyle.SetValue(index as Float)
        SetMenuOptionValue(option, styles[index])
    EndIf
EndEvent

Event OnOptionDefault(Int option)
    If option == styleOption
        DaishoCarryStyle.SetValue(0.0)
        SetMenuOptionValue(option, styles[0])
    ElseIf option == keyOption
        SetSwitchKey(-1)
    EndIf
EndEvent

Event OnOptionHighlight(Int option)
    If option == styleOption
        SetInfoText("Choose where to carry both katanas in this save. Changes apply after the current animation ends.")
    ElseIf option == keyOption
        SetInfoText("Press a keyboard key to switch katanas in this save. Reset to use the key from settings.json (G by default).")
    EndIf
EndEvent
