# Turns a readable .hex file into a program the LC-3 can load.
# Each line starts with one 4-digit hexadecimal number. The rest of the line is a comment.
param([Parameter(Mandatory)][string]$In, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference = 'Stop'

$bytes = New-Object System.Collections.Generic.List[byte]
$lineNumber = 0
foreach ($line in [IO.File]::ReadAllLines($In)) {
    $lineNumber++
    if ($line -match '^\s*(;|$)') { continue }
    if ($line -notmatch '^\s*([0-9A-Fa-f]{4})(\s|;|$)') { throw "${In}, line ${lineNumber}: expected 4 hexadecimal digits" }
    $word = [Convert]::ToInt32($Matches[1], 16)
    # LC-3 files store the big half of each number first.
    $bytes.Add([byte]($word -shr 8))
    $bytes.Add([byte]($word -band 0xFF))
}
[IO.File]::WriteAllBytes($Out, $bytes.ToArray())
