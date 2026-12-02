Imports System.Globalization

' "Recommend for this PC" (DIRT3VR's #68e16dc9, from GRID2VR's GraphicsRecommendation): the 3D render scale and Lighter
' reflections from the last 3D session's measured frame rate (LastVrSession, src/frame_timing12.h). Measured only, as in
' DIRT3VR: GRID2VR's per-GPU estimate was calibrated for GRID 2, and alternate-eye 3D costs F1 2020 differently. Used
' only when that session ran the 3D field of view and Performance toggles the launcher holds now; the render scale is
' what it tunes, from the scale the session really ran. A starting point, never a silent change: the launcher applies it
' to the controls with Undo, and the player saves or launches to keep it.
Public NotInheritable Class GraphicsRecommendation
    Public NotInheritable Class Result
        ' False: nothing to apply (no usable measurement, or other settings); Reason says why.
        Public Property Applies As Boolean
        Public Property Scale As Integer
        Public Property LighterReflections As Boolean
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

    Public Shared Function Recommend(last As LastVrSession, current As LauncherSettings) As Result
        Const AfterSession As String = "Launch VR and drive in 3D for at least 10 seconds, then choose Recommend again: it tunes from that session's measured frame rate."
        Dim measured = last?.Performance
        If measured Is Nothing Then Return New Result With {.Reason = "No measured 3D session yet. " & AfterSession}
        If Not measured.Usable OrElse measured.Scale < 50 OrElse measured.Scale > 300 Then Return New Result With {.Reason = "The last 3D session was too short to measure. " & AfterSession}
        If last.Fov <> LastVrSession.FovKey(current.VrFovWidth(), current.VrFovHeight()) OrElse last.LighterReflections <> current.LighterReflections OrElse
           last.SharedOncePerPair <> current.SharedOncePerPair Then
            Return New Result With {.Reason = "The last 3D session ran with another 3D field of view or other Performance settings, so its frame rate doesn't tell how these would run. " & AfterSession}
        End If

        Dim c = CultureInfo.CurrentCulture
        Dim ran = measured.Scale
        Dim target = measured.TargetFps.ToString("0", c)
        Dim rate = measured.FpsMedian.ToString("0", c) & " of " & target & " FPS"
        Dim gpuText = If(measured.GpuPercent.HasValue, measured.GpuPercent.Value.ToString("0", c) & "%", "an unknown load")
        Dim scaleText = ran & "%"
        Dim keep = Function(reason As String) New Result With {.Applies = True, .Scale = Nearest(ran), .LighterReflections = current.LighterReflections, .Reason = reason}
        Dim scaleTo = Function(scale As Integer, reason As String) New Result With {.Applies = True, .Scale = scale, .LighterReflections = current.LighterReflections,
            .Reason = reason & If(scale < 70, " Below 70%, a narrower 3D field of view or Helmet view (Graphics > Resolution) saves as much without blurring the picture.", "")}
        ' Mirrors and the car's reflections are the most expensive part of each 3D frame (docs/research/performance.md).
        Dim lighter = Function(reason As String) New Result With {.Applies = True, .Scale = Nearest(ran), .LighterReflections = True,
            .Reason = reason & " Lighter mirrors and car reflections take off the most expensive part of each 3D frame, so this turns them on and keeps " & Nearest(ran) & "% render scale."}
        Dim cpuAdvice = "In 3D F1 2020 renders two game frames for each headset frame, so the CPU prepares twice the headset rate. Fewer opponents, lower Crowd or Mirrors in F1 2020's own graphics settings, or a lower headset refresh rate reduce its work."
        Select Case measured.Limit
            Case "at_target"
                If measured.Dips Then
                    ' A held median can hide slow seconds; tune for those instead.
                    Dim dips = "Your last 3D session mostly held " & target & " FPS, but " &
                               If(measured.DipShare.HasValue, (measured.DipShare.Value * 100).ToString("0", c) & "% of seconds", "some seconds") & " dropped (low " & measured.FpsLow.ToString("0", c) & " FPS)"
                    Select Case measured.DipLimit
                        Case "gpu"
                            If Not current.LighterReflections Then Return lighter(dips & " because the GPU was the limit.")
                            Return scaleTo(Math.Min(StepAtOrBelow(ran * Math.Sqrt(measured.FpsLow / measured.TargetFps)), StepBelow(ran)),
                                           dips & " because the GPU was the limit, so render scale goes down from " & scaleText & ".")
                        Case "cpu"
                            Return keep(dips & " because the CPU was the limit, so render scale stays at " & scaleText & ": lowering it won't help. " & cpuAdvice)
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
                Dim lower = StepAtOrBelow(ran * Math.Sqrt(measured.FpsMedian / measured.TargetFps) * 0.95)
                Return scaleTo(Math.Min(lower, StepBelow(ran)), "The GPU was the limit at " & rate & " with these settings, so render scale goes down from " & scaleText & ".")
            Case "cpu"
                Return keep("The CPU was the limit at " & rate & " with the GPU at " & gpuText & ", so render scale stays at " & scaleText & ": lowering it won't help. " & cpuAdvice)
            Case Else
                Return scaleTo(StepBelow(ran), "Below the headset rate at " & rate & " without one clear limit, so render scale goes down one step from " & scaleText & ".")
        End Select
    End Function
End Class
