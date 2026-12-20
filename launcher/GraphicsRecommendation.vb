Imports System.Globalization

' "Recommend for this PC" (DIRT3VR's #68e16dc9, from GRID2VR's GraphicsRecommendation): the 3D render scale, Lighter
' reflections and Graphics > Quality from the last 3D session's measured frame rate (LastVrSession,
' src/frame_timing12.h). Measured only, as in DIRT3VR: GRID2VR's per-GPU estimate was calibrated for GRID 2, and
' alternate-eye 3D costs F1 2020 differently. Used only when that session ran the 3D field of view, Performance toggles
' and VR quality the launcher holds now; the render scale is tuned from the scale the session really ran. One kind of
' change at a time, so the next session shows what it did. A starting point, never a silent change: the launcher applies
' it to the controls with Undo, and the player saves or launches to keep it.
Public NotInheritable Class GraphicsRecommendation
    Public NotInheritable Class Result
        ' False: nothing to apply (no usable measurement, or other settings); Reason says why.
        Public Property Applies As Boolean
        Public Property Scale As Integer
        Public Property LighterReflections As Boolean
        ' Graphics > Quality's choices after the recommendation (the player's, with any changed option).
        Public Property Quality As New Dictionary(Of String, String)
        Public Property Reason As String = ""
    End Class

    Private Sub New()
    End Sub

    ' The render scale steps the launcher offers (LauncherSettings.VrRenderScales).
    Private Shared Function StepBelow(scale As Integer) As Integer
        Dim lower = LauncherSettings.VrRenderScales.Where(Function(s) s < scale).ToArray()
        Return If(lower.Length > 0, lower.Max(), LauncherSettings.VrRenderScales.Min())
    End Function

    Private Shared Function StepAtOrBelow(scale As Double) As Integer
        Dim lower = LauncherSettings.VrRenderScales.Where(Function(s) s <= scale).ToArray()
        Return If(lower.Length > 0, lower.Max(), LauncherSettings.VrRenderScales.Min())
    End Function

    Private Shared Function StepAbove(scale As Integer) As Integer
        Dim higher = LauncherSettings.VrRenderScales.Where(Function(s) s > scale).ToArray()
        Return If(higher.Length > 0, higher.Min(), scale)
    End Function

    ' The nearest offered step to a scale the session ran (an effective scale may be off the list).
    Private Shared Function Nearest(scale As Integer) As Integer
        Return LauncherSettings.VrRenderScales.OrderBy(Function(s) Math.Abs(s - scale)).ThenBy(Function(s) s).First()
    End Function

    ' The options (of these costs) a session runs heavier than the preset has them; options the game holds at custom values
    ' (no catalog choice) are unknown and left out.
    Public Shared Function HeavierThan(effective As IDictionary(Of String, String), preset As GraphicsCatalog.Preset, costs As String()) As List(Of String)
        Dim catalog = GraphicsCatalog.Current
        Dim result As New List(Of String)
        For Each category In catalog.Categories.Where(Function(c) costs.Contains(c.Cost))
            Dim now As String = Nothing, wanted As String = Nothing
            If Not effective.TryGetValue(category.Field, now) OrElse Not preset.Values.TryGetValue(category.Field, wanted) Then Continue For
            If category.Choices.FindIndex(Function(c) c.Id = now) > category.Choices.FindIndex(Function(c) c.Id = wanted) Then result.Add(category.Field)
        Next
        Return result
    End Function

    Private Shared Function Labels(fields As IEnumerable(Of String)) As String
        Dim names = fields.Select(Function(name) GraphicsCatalog.Current.CategoryOf(name).Label.ToLowerInvariant()).ToList()
        If names.Count <= 1 Then Return String.Join("", names)
        If names.Count > 4 Then Return String.Join(", ", names.Take(3)) & " and " & (names.Count - 3) & " other options"
        Return String.Join(", ", names.Take(names.Count - 1)) & " and " & names.Last()
    End Function

    ' current: the launcher's settings now; currentQuality: what a session would run with now (the game's settings with
    ' Graphics > Quality over them, GraphicsCatalog.Effective).
    Public Shared Function Recommend(last As LastVrSession, current As LauncherSettings, currentQuality As IDictionary(Of String, String)) As Result
        Const AfterSession As String = "Launch VR and drive in 3D for at least 10 seconds, then choose Recommend again: it tunes from that session's measured frame rate."
        Dim catalog = GraphicsCatalog.Current
        Dim measured = last?.Performance
        If measured Is Nothing Then Return New Result With {.Reason = "No measured 3D session yet. " & AfterSession}
        If Not measured.Usable OrElse measured.Scale < 50 OrElse measured.Scale > 300 Then Return New Result With {.Reason = "The last 3D session was too short to measure. " & AfterSession}
        If last.FrameGeneration OrElse current.FrameGeneration Then
            Return New Result With {.Reason = "Recommend tunes 3D for the headset's full frame rate. Turn Frame generation off, Launch VR and drive in 3D for at least 10 seconds, then choose Recommend again."}
        End If
        Dim sameQuality = last.VrQuality IsNot Nothing AndAlso catalog.Format(last.VrQuality) = catalog.Format(currentQuality)
        If last.Fov <> LastVrSession.FovKey(current.VrFovWidth(), current.VrFovHeight()) OrElse last.LighterReflections <> current.LighterReflections OrElse
           last.SharedOncePerPair <> current.SharedOncePerPair OrElse last.AntiAliasing <> current.VrAntiAliasing OrElse
           (current.VrAntiAliasing = "dlss" AndAlso last.DlssMode <> current.VrDlssMode) OrElse Not sameQuality Then
            Return New Result With {.Reason = "The last 3D session ran with another 3D field of view, VR quality, anti-aliasing or Performance settings, so its frame rate doesn't tell how these would run. " & AfterSession}
        End If

        Dim c = CultureInfo.CurrentCulture
        Dim ran = measured.Scale
        Dim target = measured.TargetFps.ToString("0", c)
        Dim rate = measured.FpsMedian.ToString("0", c) & " of " & target & " FPS"
        Dim gpuText = If(measured.GpuPercent.HasValue, measured.GpuPercent.Value.ToString("0", c) & "%", "an unknown load")
        Dim scaleText = ran & "%"
        Dim choices = Function() New Dictionary(Of String, String)(catalog.Normalize(current.VrGraphicsQuality))
        Dim keep = Function(reason As String) New Result With {.Applies = True, .Scale = Nearest(ran), .LighterReflections = current.LighterReflections, .Quality = choices(), .Reason = reason}
        Dim scaleTo = Function(scale As Integer, reason As String) New Result With {.Applies = True, .Scale = scale, .LighterReflections = current.LighterReflections, .Quality = choices(),
            .Reason = reason & If(scale < 70, " Below 70%, a narrower 3D field of view or Helmet view (Graphics > Resolution) saves as much without blurring the picture.", "")}
        ' Mirrors and the car's reflections are the most expensive part of each 3D frame (docs/research/performance.md).
        Dim lighter = Function(reason As String) New Result With {.Applies = True, .Scale = Nearest(ran), .LighterReflections = True, .Quality = choices(),
            .Reason = reason & " Lighter mirrors and car reflections take off the most expensive part of each 3D frame, so this turns them on and keeps " & Nearest(ran) & "% render scale."}
        ' The GPU-heavy options above a VR preset come down to it; the others stay.
        Dim toPreset = Function(id As String, reason As String) As Result
                           Dim preset = catalog.PresetById(id)
                           Dim heavier = HeavierThan(currentQuality, preset, {"gpu", "both"})
                           If heavier.Count = 0 Then Return Nothing
                           Dim result = keep(reason & " " & Char.ToUpper(Labels(heavier)(0)) & Labels(heavier).Substring(1) & " " & If(heavier.Count = 1, "goes", "go") & " down to " &
                                             preset.Label & "'s, and render scale stays at " & Nearest(ran) & "%.")
                           For Each heavy In heavier
                               result.Quality(heavy) = preset.Values(heavy)
                           Next
                           Return result
                       End Function
        ' The CPU's share: crowd, mirrors, particles and ground cover one step down each.
        Dim cpuStep = Function(reason As String) As Result
                          Dim lowered As New List(Of String)
                          Dim result = keep("")
                          For Each category In catalog.Categories.Where(Function(item) item.Cost = "cpu" OrElse item.Cost = "both")
                              Dim now As String = Nothing
                              If Not currentQuality.TryGetValue(category.Field, now) Then Continue For
                              Dim index = category.Choices.FindIndex(Function(item) item.Id = now)
                              If index <= 0 Then Continue For
                              result.Quality(category.Field) = category.Choices(index - 1).Id
                              lowered.Add(category.Field)
                          Next
                          If lowered.Count = 0 Then Return keep(reason & " Its CPU-heavy options are already at their lowest; fewer opponents or a lower headset refresh rate reduce its work.")
                          result.Reason = reason & " " & Char.ToUpper(Labels(lowered)(0)) & Labels(lowered).Substring(1) & " go one step down, which reduces the CPU's work."
                          Return result
                      End Function
        Const CpuNote As String = " In 3D F1 2020 renders two game frames for each headset frame, so the CPU prepares twice the headset rate; render scale won't help."
        Select Case measured.Limit
            Case "at_target"
                If measured.Dips Then
                    ' A held median can hide slow seconds; tune for those instead.
                    Dim dips = "Your last 3D session mostly held " & target & " FPS, but " &
                               If(measured.DipShare.HasValue, (measured.DipShare.Value * 100).ToString("0", c) & "% of seconds", "some seconds") & " dropped (low " & measured.FpsLow.ToString("0", c) & " FPS)"
                    Select Case measured.DipLimit
                        Case "gpu"
                            If Not current.LighterReflections Then Return lighter(dips & " because the GPU was the limit.")
                            Return If(toPreset(GraphicsCatalog.VrBalancedId, dips & " because the GPU was the limit."),
                                      scaleTo(Math.Min(StepAtOrBelow(ran * Math.Sqrt(measured.FpsLow / measured.TargetFps)), StepBelow(ran)),
                                              dips & " because the GPU was the limit, so render scale goes down from " & scaleText & "."))
                        Case "cpu"
                            Return cpuStep(dips & " because the CPU was the limit." & CpuNote)
                        Case Else
                            Return keep(dips & " without one clear limit, so render scale stays at " & scaleText & ". Fewer opponents or a lower render scale can smooth them.")
                    End Select
                End If
                If measured.GpuPercent.HasValue AndAlso measured.GpuPercent.Value < 70 AndAlso StepAbove(ran) > ran Then
                    Return scaleTo(StepAbove(ran), "Your last 3D session held " & target & " FPS with these settings and the GPU at " & gpuText & ", so render scale goes up one step. Choose Recommend again after the next session.")
                End If
                Return keep("Your last 3D session held " & target & " FPS at " & scaleText & " with these settings, with the GPU at " & gpuText & ". Keep them.")
            Case "gpu"
                If Not current.LighterReflections Then Return lighter("The GPU was the limit at " & rate & ".")
                Dim balanced = toPreset(GraphicsCatalog.VrBalancedId, "The GPU was the limit at " & rate & ".")
                If balanced IsNot Nothing Then Return balanced
                Dim lower = StepAtOrBelow(ran * Math.Sqrt(measured.FpsMedian / measured.TargetFps) * 0.95)
                ' Below 80%, VR Performance's lighter effects cost less sharpness than a lower scale.
                If lower < 80 Then
                    Dim performance = toPreset("vrperformance", "The GPU was the limit at " & rate & ", and a render scale below 80% would blur the picture.")
                    If performance IsNot Nothing Then Return performance
                End If
                Return scaleTo(Math.Min(lower, StepBelow(ran)), "The GPU was the limit at " & rate & " with these settings, so render scale goes down from " & scaleText & ".")
            Case "cpu"
                Return cpuStep("The CPU was the limit at " & rate & " with the GPU at " & gpuText & "." & CpuNote)
            Case Else
                Return scaleTo(StepBelow(ran), "Below the headset rate at " & rate & " without one clear limit, so render scale goes down one step from " & scaleText & ".")
        End Select
    End Function
End Class
