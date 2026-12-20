Imports System.Drawing
Imports System.Windows.Forms

' Settings > Diagnostics > Clean up (Cleanup.vb): what F12020VR no longer needs, each with a tick, from DiRT1VR's
' launcher/Classic/CleanupDialog.cs (6ba789a). Move to Recycle Bin closes with OK; Chosen then holds the ticked entries.
Public NotInheritable Class CleanupForm
    Inherits LauncherForm

    Private ReadOnly boxes As New List(Of (Box As CheckBox, Item As CleanupItem))
    Private ReadOnly total As New Label With {.Name = "CleanupTotal", .AutoSize = True, .MaximumSize = New Size(540, 0), .Margin = New Padding(0, 8, 0, 0)}

    Public Sub New(plan As CleanupPlan)
        Text = "Clean up"
        Font = New Font("Segoe UI", 10) : AutoScaleMode = AutoScaleMode.Dpi
        StartPosition = FormStartPosition.CenterParent : MinimizeBox = False : MaximizeBox = False : ShowInTaskbar = False
        FormBorderStyle = FormBorderStyle.FixedDialog : AutoSize = True : AutoSizeMode = AutoSizeMode.GrowAndShrink
        Dim empty = plan.Items.Count = 0
        Dim stack As New FlowLayoutPanel With {.FlowDirection = FlowDirection.TopDown, .WrapContents = False, .AutoSize = True, .Padding = New Padding(16)}
        stack.Controls.Add(Line("CleanupIntro", If(empty, "Nothing to clean up: F12020VR has no old logs, downloads or leftovers here.",
                                                     "Files F12020VR made and no longer needs. Ticked ones move to the Recycle Bin, so you can still restore them. Settings, profiles, driving controls and F1 2020's own files are never listed."), False))
        If Not empty Then
            Dim list As New FlowLayoutPanel With {.Name = "CleanupItems", .FlowDirection = FlowDirection.TopDown, .WrapContents = False, .AutoScroll = True,
                                                  .Width = 560, .Height = Math.Min(380, 20 + 58 * plan.Items.Count), .Margin = New Padding(0, 10, 0, 0)}
            For Each item In plan.Items
                Dim box As New CheckBox With {.Text = item.What & " (" & item.Size & ")" & vbLf & item.Path, .Checked = item.Ticked, .AutoSize = True,
                                              .MaximumSize = New Size(520, 0), .Margin = New Padding(0, 4, 0, 4), .AccessibleName = item.What, .UseMnemonic = False}
                AddHandler box.CheckedChanged, Sub() Count()
                boxes.Add((box, item))
                list.Controls.Add(box)
            Next
            stack.Controls.Add(list)
            stack.Controls.Add(total)
            Count()
        End If
        For Each note In plan.Notes
            stack.Controls.Add(Line("CleanupNote", note, True))
        Next
        Dim ok As New Button With {.Name = "CleanupMove", .Text = If(empty, "OK", "Move to Recycle Bin"), .AutoSize = True, .DialogResult = DialogResult.OK}
        Dim cancel As New Button With {.Name = "CleanupCancel", .Text = If(empty, "Close", "Cancel"), .AutoSize = True, .DialogResult = DialogResult.Cancel}
        Dim buttons As New FlowLayoutPanel With {.FlowDirection = FlowDirection.RightToLeft, .AutoSize = True, .Width = 560, .Margin = New Padding(0, 14, 0, 0)}
        buttons.Controls.AddRange({cancel, ok})
        stack.Controls.Add(buttons)
        Controls.Add(stack)
        AcceptButton = ok : CancelButton = cancel
    End Sub

    ' Shows the plan: the ticked entries after Move to Recycle Bin, Nothing after Cancel or when there was nothing to
    ' list. Tests replace it.
    Public Shared Property Choose As Func(Of IWin32Window, CleanupPlan, List(Of CleanupItem)) =
        Function(owner, plan)
            Using dialog As New CleanupForm(plan)
                Return If(dialog.ShowDialog(owner) = DialogResult.OK AndAlso plan.Items.Count > 0, dialog.Chosen, Nothing)
            End Using
        End Function

    ' The ticked entries (Move to Recycle Bin acts on these).
    Public ReadOnly Property Chosen As List(Of CleanupItem)
        Get
            Return boxes.Where(Function(b) b.Box.Checked).Select(Function(b) b.Item).ToList()
        End Get
    End Property

    Private Sub Count()
        total.Text = Cleanup.Total(Chosen)
    End Sub

    Private Shared Function Line(name As String, value As String, muted As Boolean) As Label
        Return New Label With {.Name = name, .Text = value, .AutoSize = True, .MaximumSize = New Size(540, 0), .Margin = New Padding(0, If(muted, 8, 0), 0, 0), .UseMnemonic = False}
    End Function
End Class
