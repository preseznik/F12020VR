Imports System.Windows.Forms

' Settings > Launcher preferences > Tutorial (the user's request, 2026-12-20: "far less text", the full text optional,
' off by default). Each note under an option has a brief text, one short line or none, and its full explanation; the
' launcher shows the brief one unless Tutorial is on. Help / About's Instructions keep the full guide either way.
Public NotInheritable Class TutorialNote
    Inherits Label

    Private shownFull As Boolean

    Public Sub New(name As String, brief As String, full As String)
        Me.Name = name
        AutoSize = True : Margin = New Padding(0, 0, 0, 8) : UseMnemonic = False
        SetTexts(brief, full)
    End Sub

    Private briefText As String = "", fullText As String = ""
    Public ReadOnly Property Brief As String
        Get
            Return briefText
        End Get
    End Property
    Public ReadOnly Property Full As String
        Get
            Return fullText
        End Get
    End Property

    ' For a note whose text follows a choice (Controls > VR's recenter key).
    Public Sub SetTexts(brief As String, full As String)
        briefText = If(brief, "") : fullText = If(full, "")
        ShowFull(shownFull)
    End Sub

    ' A note without a brief text is left out entirely while Tutorial is off (VerticalStack skips it).
    Public ReadOnly Property Hidden As Boolean
        Get
            Return Not shownFull AndAlso Brief = ""
        End Get
    End Property

    Public Sub ShowFull(value As Boolean)
        shownFull = value
        Text = If(value, Full, Brief)
        Visible = Not Hidden
    End Sub

    ' Every note under root: the full explanations (Tutorial on) or the brief ones.
    Public Shared Sub Apply(root As Control, tutorial As Boolean)
        For Each child As Control In root.Controls
            Dim note = TryCast(child, TutorialNote)
            If note IsNot Nothing Then note.ShowFull(tutorial)
            Apply(child, tutorial)
        Next
    End Sub
End Class
