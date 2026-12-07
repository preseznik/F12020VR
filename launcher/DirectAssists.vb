Imports System.Windows.Forms

' Launcher > Difficulty and assists (ProJict f4fa991e, docs/research/direct-start.md "Difficulty and assists"): F1 2020's
' AI difficulty, driving assists, damage and flashbacks for the direct start, as GRID Autosport VR's Difficulty tab and
' DIRT3VR's direct start offer them. F1 2020's benchmark file has no such values and its start keeps the player's own
' settings (Settings > Gameplay and Assists in the game), so the choices go to the game as F12020VR_DIRECT_ASSISTS
' ("index=value" pairs) and src/direct_start.cpp answers the game's reads of those settings for the session; the
' player's profile is never written. "game" keeps the player's own setting. The values are F1 2020's own (its assist
' presets, adb300): 0 is off, the highest is the most help.
Public NotInheritable Class DirectAssists
    Private Sub New()
    End Sub

    Public Structure Choice
        Public Id As String
        Public Label As String
        Public Value As Integer
        Public Sub New(id As String, label As String, value As Integer)
            Me.Id = id : Me.Label = label : Me.Value = value
        End Sub
    End Structure

    ' DifficultySystem's indices (the settings' names in F1 2020: ai_strength, flashbacks, braking_assist, abs,
    ' traction_control, dynamic_racing_line, gearbox, vehicle_damage).
    Public Const AiIndex As Integer = 0, FlashbacksIndex As Integer = 1, BrakingIndex As Integer = 3, AbsIndex As Integer = 4,
                 TractionIndex As Integer = 5, RacingLineIndex As Integer = 6, GearboxIndex As Integer = 8, DamageIndex As Integer = 14
    Public Const MaximumAiLevel As Integer = 110
    Public Const GameSetting As String = "Game setting"

    Public Shared ReadOnly Gearboxes As Choice() = {New Choice("game", GameSetting, -1), New Choice("automatic", "Automatic", 3), New Choice("suggested", "Manual with suggested gear", 2), New Choice("manual", "Manual", 1)}
    Public Shared ReadOnly BrakingAssists As Choice() = {New Choice("game", GameSetting, -1), New Choice("off", "Off", 0), New Choice("low", "Low", 1), New Choice("medium", "Medium", 2), New Choice("high", "High", 3)}
    Public Shared ReadOnly AbsChoices As Choice() = {New Choice("game", GameSetting, -1), New Choice("on", "On", 1), New Choice("off", "Off (needs braking assist off)", 0)}
    Public Shared ReadOnly TractionControls As Choice() = {New Choice("game", GameSetting, -1), New Choice("off", "Off", 0), New Choice("medium", "Medium", 1), New Choice("full", "Full", 2)}
    Public Shared ReadOnly RacingLines As Choice() = {New Choice("game", GameSetting, -1), New Choice("off", "Off", 0), New Choice("corners", "Corners only", 1), New Choice("full", "Full", 2)}
    Public Shared ReadOnly Damages As Choice() = {New Choice("game", GameSetting, -1), New Choice("off", "Off", 0), New Choice("reduced", "Reduced", 1), New Choice("full", "Full", 2), New Choice("simulation", "Simulation", 3)}
    Public Shared ReadOnly FlashbackChoices As Choice() = {New Choice("game", GameSetting, -1), New Choice("on", "On", 1), New Choice("off", "Off", 0)}
    ' The AI difficulty list: the game's own, then 0 to 110 in fives.
    Public Shared ReadOnly AiLevels As Integer() = New Integer() {-1}.Concat(Enumerable.Range(0, MaximumAiLevel \ 5 + 1).Select(Function(n) n * 5)).ToArray()

    Private Shared Function Find(choices As Choice(), id As String) As Choice?
        For Each item In choices
            If item.Id = id Then Return item
        Next
        Return Nothing
    End Function

    Public Shared Sub Validate(settings As LauncherSettings)
        If settings.DirectAiLevel <> -1 AndAlso (settings.DirectAiLevel < 0 OrElse settings.DirectAiLevel > MaximumAiLevel) Then Throw New IOException("Choose an AI difficulty from 0 to " & MaximumAiLevel & ", or Game setting.")
        For Each pair In {(Gearboxes, settings.DirectGearbox, "gearbox"), (BrakingAssists, settings.DirectBrakingAssist, "braking assist"), (AbsChoices, settings.DirectAbs, "ABS"),
                          (TractionControls, settings.DirectTractionControl, "traction control"), (RacingLines, settings.DirectRacingLine, "racing line"),
                          (Damages, settings.DirectDamage, "damage"), (FlashbackChoices, settings.DirectFlashbacks, "flashbacks")}
            If Not Find(pair.Item1, pair.Item2).HasValue Then Throw New IOException("Choose one of the listed settings for " & pair.Item3 & ".")
        Next
        ' F1 2020 keeps ABS on while braking assist is on.
        If settings.DirectAbs = "off" AndAlso settings.DirectBrakingAssist <> "off" Then Throw New IOException("ABS can only be off with braking assist off, as in F1 2020.")
    End Sub

    ' F12020VR_DIRECT_ASSISTS for the session: the chosen settings as "index=value" pairs, "" when every one is the game's.
    Public Shared Function Environment(settings As LauncherSettings) As String
        Dim pairs As New List(Of String)()
        If settings.DirectAiLevel >= 0 Then pairs.Add(AiIndex & "=" & Math.Min(settings.DirectAiLevel, MaximumAiLevel))
        For Each item In {(FlashbacksIndex, FlashbackChoices, settings.DirectFlashbacks), (BrakingIndex, BrakingAssists, settings.DirectBrakingAssist), (AbsIndex, AbsChoices, settings.DirectAbs),
                          (TractionIndex, TractionControls, settings.DirectTractionControl), (RacingLineIndex, RacingLines, settings.DirectRacingLine),
                          (GearboxIndex, Gearboxes, settings.DirectGearbox), (DamageIndex, Damages, settings.DirectDamage)}
            Dim chosen = Find(item.Item2, item.Item3)
            If chosen.HasValue AndAlso chosen.Value.Value >= 0 Then pairs.Add(item.Item1 & "=" & chosen.Value.Value)
        Next
        Return String.Join(",", pairs)
    End Function

    ' The lab's --assists (this session only): "ai=85,gearbox=automatic,braking=off,abs=on,tc=off,line=corners,
    ' damage=full,flashbacks=off", any of them, with the launcher's ids; the result is validated as the window's.
    Public Shared Sub Apply(settings As LauncherSettings, text As String)
        For Each part In text.Split(","c, StringSplitOptions.RemoveEmptyEntries Or StringSplitOptions.TrimEntries)
            Dim pair = part.Split("="c)
            If pair.Length <> 2 Then Throw New ArgumentException("--assists takes name=value pairs, such as gearbox=automatic,tc=off.")
            Dim value = pair(1).ToLowerInvariant()
            Select Case pair(0).ToLowerInvariant()
                Case "ai"
                    Dim level As Integer
                    settings.DirectAiLevel = If(value = "game", -1, If(Integer.TryParse(value, Globalization.NumberStyles.None, Globalization.CultureInfo.InvariantCulture, level), level, -2))
                Case "gearbox" : settings.DirectGearbox = value
                Case "braking" : settings.DirectBrakingAssist = value
                Case "abs" : settings.DirectAbs = value
                Case "tc" : settings.DirectTractionControl = value
                Case "line" : settings.DirectRacingLine = value
                Case "damage" : settings.DirectDamage = value
                Case "flashbacks" : settings.DirectFlashbacks = value
                Case Else : Throw New ArgumentException("--assists knows ai, gearbox, braking, abs, tc, line, damage and flashbacks.")
            End Select
        Next
        Try
            Validate(settings)
        Catch ex As IOException
            Throw New ArgumentException("--assists: " & ex.Message, ex)
        End Try
    End Sub

    ' The session's F12020VR_DIRECT_ASSISTS: set for a direct start with choices, removed otherwise (a lab's --research-env
    ' may set it afterwards).
    Public Shared Sub Configure(start As ProcessStartInfo, settings As LauncherSettings, direct As Boolean)
        Dim value = If(direct, Environment(settings), "")
        If value <> "" Then start.Environment("F12020VR_DIRECT_ASSISTS") = value Else start.Environment.Remove("F12020VR_DIRECT_ASSISTS")
    End Sub

    ' One line for the launcher and session.txt: what the direct start changes ("" when nothing).
    Public Shared Function Describe(settings As LauncherSettings) As String
        Dim parts As New List(Of String)()
        If settings.DirectAiLevel >= 0 Then parts.Add("AI " & settings.DirectAiLevel)
        For Each item In {(Gearboxes, settings.DirectGearbox, "gearbox"), (BrakingAssists, settings.DirectBrakingAssist, "braking assist"), (AbsChoices, settings.DirectAbs, "ABS"),
                          (TractionControls, settings.DirectTractionControl, "traction control"), (RacingLines, settings.DirectRacingLine, "racing line"),
                          (Damages, settings.DirectDamage, "damage"), (FlashbackChoices, settings.DirectFlashbacks, "flashbacks")}
            Dim chosen = Find(item.Item1, item.Item2)
            If chosen.HasValue AndAlso chosen.Value.Value >= 0 Then parts.Add(item.Item3 & " " & chosen.Value.Label.Split(" "c)(0).ToLowerInvariant())
        Next
        Return String.Join(", ", parts)
    End Function
End Class

' The section's controls; MainForm builds it under Launcher, and it applies to Practice and Race only.
Public NotInheritable Class DirectAssistsPicker
    Private ReadOnly ai As New ComboBox With {.Name = "DirectAiLevel", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly gearbox As New ComboBox With {.Name = "DirectGearbox", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly braking As New ComboBox With {.Name = "DirectBrakingAssist", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly abs As New ComboBox With {.Name = "DirectAbs", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly traction As New ComboBox With {.Name = "DirectTractionControl", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly racingLine As New ComboBox With {.Name = "DirectRacingLine", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly damage As New ComboBox With {.Name = "DirectDamage", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private ReadOnly flashbacks As New ComboBox With {.Name = "DirectFlashbacks", .DropDownStyle = ComboBoxStyle.DropDownList}
    Private adjusting As Boolean

    Private ReadOnly Property Lists As (Box As ComboBox, Choices As DirectAssists.Choice())()
        Get
            Return {(gearbox, DirectAssists.Gearboxes), (braking, DirectAssists.BrakingAssists), (abs, DirectAssists.AbsChoices), (traction, DirectAssists.TractionControls),
                    (racingLine, DirectAssists.RacingLines), (damage, DirectAssists.Damages), (flashbacks, DirectAssists.FlashbackChoices)}
        End Get
    End Property

    Public Sub Build(section As Control, owner As Control)
        For Each level In DirectAssists.AiLevels
            ai.Items.Add(If(level < 0, DirectAssists.GameSetting, If(level = 0, "0 (easiest)", If(level = DirectAssists.MaximumAiLevel, level & " (hardest)", level.ToString(Globalization.CultureInfo.InvariantCulture)))))
        Next
        For Each list In Lists
            list.Box.Items.AddRange(list.Choices.Select(Function(c) CObj(c.Label)).ToArray())
        Next
        LauncherLayout.StyleChoice(ai, owner)
        For Each list In Lists
            LauncherLayout.StyleChoice(list.Box, owner)
        Next
        LauncherLayout.Field(section, "AI difficulty", ai)
        LauncherLayout.Field(section, "Gearbox", gearbox)
        LauncherLayout.Field(section, "Braking assist", braking)
        LauncherLayout.Field(section, "ABS", abs)
        LauncherLayout.Field(section, "Traction control", traction)
        LauncherLayout.Field(section, "Racing line", racingLine)
        LauncherLayout.Field(section, "Damage", damage)
        LauncherLayout.Field(section, "Flashbacks", flashbacks)
        ' F1 2020 keeps ABS on with braking assist: ABS off turns braking assist off, and braking assist turns ABS back on.
        AddHandler abs.SelectedIndexChanged, Sub()
                                                 If adjusting OrElse Selected(abs, DirectAssists.AbsChoices) <> "off" Then Return
                                                 adjusting = True
                                                 braking.SelectedIndex = Array.FindIndex(DirectAssists.BrakingAssists, Function(c) c.Id = "off")
                                                 adjusting = False
                                             End Sub
        AddHandler braking.SelectedIndexChanged, Sub()
                                                     If adjusting OrElse Selected(braking, DirectAssists.BrakingAssists) = "off" OrElse Selected(abs, DirectAssists.AbsChoices) <> "off" Then Return
                                                     adjusting = True
                                                     abs.SelectedIndex = Array.FindIndex(DirectAssists.AbsChoices, Function(c) c.Id = "on")
                                                     adjusting = False
                                                 End Sub
    End Sub

    Private Shared Function Selected(box As ComboBox, choices As DirectAssists.Choice()) As String
        Return choices(Math.Clamp(box.SelectedIndex, 0, choices.Length - 1)).Id
    End Function

    Private Shared Sub ShowChoice(box As ComboBox, choices As DirectAssists.Choice(), id As String)
        box.SelectedIndex = Math.Max(0, Array.FindIndex(choices, Function(c) c.Id = id))
    End Sub

    Public Sub Show(settings As LauncherSettings)
        adjusting = True
        Try
            ai.SelectedIndex = Math.Max(0, Array.IndexOf(DirectAssists.AiLevels, settings.DirectAiLevel))
            ShowChoice(gearbox, DirectAssists.Gearboxes, settings.DirectGearbox)
            ShowChoice(braking, DirectAssists.BrakingAssists, settings.DirectBrakingAssist)
            ShowChoice(abs, DirectAssists.AbsChoices, settings.DirectAbs)
            ShowChoice(traction, DirectAssists.TractionControls, settings.DirectTractionControl)
            ShowChoice(racingLine, DirectAssists.RacingLines, settings.DirectRacingLine)
            ShowChoice(damage, DirectAssists.Damages, settings.DirectDamage)
            ShowChoice(flashbacks, DirectAssists.FlashbackChoices, settings.DirectFlashbacks)
        Finally
            adjusting = False
        End Try
    End Sub

    Public Sub Read(settings As LauncherSettings)
        settings.DirectAiLevel = DirectAssists.AiLevels(Math.Clamp(ai.SelectedIndex, 0, DirectAssists.AiLevels.Length - 1))
        settings.DirectGearbox = Selected(gearbox, DirectAssists.Gearboxes)
        settings.DirectBrakingAssist = Selected(braking, DirectAssists.BrakingAssists)
        settings.DirectAbs = Selected(abs, DirectAssists.AbsChoices)
        settings.DirectTractionControl = Selected(traction, DirectAssists.TractionControls)
        settings.DirectRacingLine = Selected(racingLine, DirectAssists.RacingLines)
        settings.DirectDamage = Selected(damage, DirectAssists.Damages)
        settings.DirectFlashbacks = Selected(flashbacks, DirectAssists.FlashbackChoices)
    End Sub

    ' Practice and Race only: Normal uses the game's menus, where these are set.
    Public Sub Enable(direct As Boolean)
        ai.Enabled = direct
        For Each list In Lists
            list.Box.Enabled = direct
        Next
    End Sub
End Class
