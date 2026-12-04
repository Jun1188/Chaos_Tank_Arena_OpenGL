<#
.SYNOPSIS
    Writes the Chaos Tank Arena dungeon using Windows PowerShell 5.1 or later.
.PARAMETER OutputMap
    Destination JSON path. Defaults to assets/maps/arena.json in this repository.
.PARAMETER Seed
    Seed for room dimensions, wall heights, and barrel positions. Defaults to 4817.
.EXAMPLE
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File tools/Generate-DungeonMap.ps1
#>
[CmdletBinding()]
param(
    [string]$OutputMap,
    [int]$Seed = 4817
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

if ([string]::IsNullOrEmpty($OutputMap)) {
    $OutputMap = Join-Path $PSScriptRoot '..\assets\maps\arena.json'
}

$width = 240
$depth = 300
$wallThickness = 2.5
$halfWall = $wallThickness / 2
$halfDoor = 6
$corridorWallHeight = 4.5
$random = [System.Random]::new($Seed)
$walls = [System.Collections.Generic.List[object]]::new()
$laneMarks = [System.Collections.Generic.List[object]]::new()

function Add-Wall([bool]$AlongX, [double]$Cross, [double]$Start, [double]$End, [double]$Height) {
    $middle = ($Start + $End) / 2
    $length = $End - $Start
    if ($AlongX) {
        $walls.Add([ordered]@{ x = $middle; z = $Cross; width = $length; depth = $wallThickness; height = $Height })
    }
    else {
        $walls.Add([ordered]@{ x = $Cross; z = $middle; width = $wallThickness; depth = $length; height = $Height })
    }
}

function Add-RoomSide([bool]$AlongX, [double]$Cross, [double]$Center, [double]$HalfSpan,
    [bool]$HasDoor, [double]$Height) {
    # The ends reach the outer edges of crossing walls, giving a full-thickness overlap.
    $start = $Center - $HalfSpan - $halfWall
    $end = $Center + $HalfSpan + $halfWall
    if ($HasDoor) {
        Add-Wall $AlongX $Cross $start ($Center - $halfDoor) $Height
        Add-Wall $AlongX $Cross ($Center + $halfDoor) $end $Height
    }
    else {
        Add-Wall $AlongX $Cross $start $end $Height
    }
}

$halfWidth = $width / 2
$halfDepth = $depth / 2
foreach ($sign in @(-1, 1)) {
    Add-Wall $true ($sign * ($halfDepth - $halfWall)) (-$halfWidth) $halfWidth 8
    Add-Wall $false ($sign * ($halfWidth - $halfWall)) (-$halfDepth) $halfDepth 8
}

# Consecutive rooms form a single route. Negative Z is north.
$rooms = @(for ($row = 0; $row -lt 4; ++$row) {
    $columns = if ($row % 2 -eq 0) { -80, 0, 80 } else { 80, 0, -80 }
    foreach ($x in $columns) {
        [pscustomobject]@{
            X = $x
            Z = 108 - 72 * $row
            HalfWidth = $random.Next(29, 33)
            HalfDepth = $random.Next(25, 29)
            Height = $random.Next(10, 13) / 2
            Doors = @()
        }
    }
})

for ($i = 1; $i -lt $rooms.Count; ++$i) {
    $from = $rooms[$i - 1]
    $to = $rooms[$i]
    if ($from.Z -eq $to.Z) {
        if ($from.X -lt $to.X) { $west = $from; $east = $to }
        else { $west = $to; $east = $from }
        $west.Doors += 'East'
        $east.Doors += 'West'
        $start = $west.X + $west.HalfWidth - $halfWall
        $end = $east.X - $east.HalfWidth + $halfWall
        foreach ($sign in @(-1, 1)) {
            Add-Wall $true ($from.Z + $sign * ($halfDoor + $halfWall)) $start $end $corridorWallHeight
        }
        $laneMarks.Add([ordered]@{ x = ($start + $end) / 2; z = $from.Z })
    }
    else {
        $from.Doors += 'North'
        $to.Doors += 'South'
        $start = $to.Z + $to.HalfDepth - $halfWall
        $end = $from.Z - $from.HalfDepth + $halfWall
        foreach ($sign in @(-1, 1)) {
            Add-Wall $false ($from.X + $sign * ($halfDoor + $halfWall)) $start $end $corridorWallHeight
        }
        $laneMarks.Add([ordered]@{ x = $from.X; z = ($start + $end) / 2 })
    }
}

foreach ($room in $rooms) {
    Add-RoomSide $true ($room.Z - $room.HalfDepth) $room.X $room.HalfWidth ($room.Doors -contains 'North') $room.Height
    Add-RoomSide $true ($room.Z + $room.HalfDepth) $room.X $room.HalfWidth ($room.Doors -contains 'South') $room.Height
    Add-RoomSide $false ($room.X - $room.HalfWidth) $room.Z $room.HalfDepth ($room.Doors -contains 'West') ($room.Height - 0.5)
    Add-RoomSide $false ($room.X + $room.HalfWidth) $room.Z $room.HalfDepth ($room.Doors -contains 'East') ($room.Height - 0.5)
}

$startRoom = $rooms[0]
$goalRoom = $rooms[-1]
$enemyTypes = @('red', 'heavy', 'hover')
$enemies = @(for ($i = 1; $i -lt $rooms.Count; ++$i) {
    $room = $rooms[$i]
    $patrol = @(
        [ordered]@{ x = $room.X - 10; z = $room.Z + 8 }
        [ordered]@{ x = $room.X + 10; z = $room.Z + 8 }
        [ordered]@{ x = $room.X + 10; z = $room.Z - 8 }
        [ordered]@{ x = $room.X - 10; z = $room.Z - 8 }
    )
    $entry = $patrol[($i - 1) % $patrol.Count]
    $next = $patrol[$i % $patrol.Count]
    $yaw = [Math]::Atan2(($entry.x - $next.x), ($entry.z - $next.z)) * 180 / [Math]::PI
    $enemy = [ordered]@{
        x = $entry.x; z = $entry.z; yaw = $yaw; type = $enemyTypes[($i - 1) % $enemyTypes.Count]; patrol = $patrol
    }
    if ($enemy.type -eq 'hover') {
        $enemy['patrolSpline'] = [ordered]@{ enabled = $true; closed = $true; tension = 0; samples = 8 }
    }
    $enemy
})

# Keep props outside the patrol loops and away from the door approaches.
$ramps = @(foreach ($i in @(2, 5, 8)) {
    $room = $rooms[$i]
    [ordered]@{ x = $room.X + 21; z = $room.Z - 14; width = 6; length = 12; height = 2.5 }
})
$barrels = @(for ($i = 1; $i -lt $rooms.Count; ++$i) {
    $room = $rooms[$i]
    [ordered]@{ x = $room.X - $random.Next(19, 23); z = $room.Z + $random.Next(12, 17) }
    [ordered]@{ x = $room.X + $random.Next(18, 22); z = $room.Z + $random.Next(13, 18) }
})

$map = [ordered]@{
    version = 1
    width = $width
    depth = $depth
    cellSize = 1
    player = [ordered]@{ x = $startRoom.X; z = $startRoom.Z + 13; yaw = -60 }
    goal = [ordered]@{ x = $goalRoom.X; z = $goalRoom.Z - 16 }
    walls = $walls.ToArray()
    ramps = $ramps
    enemies = $enemies
    barrels = $barrels
    laneMarks = $laneMarks.ToArray()
    barricade = [ordered]@{ x = $startRoom.X - 15; z = $startRoom.Z - 9; width = 3; depth = 1; height = 2.1 }
}

$output = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputMap)
$newline = [Environment]::NewLine
if ([System.IO.File]::Exists($output) -and -not ([System.IO.File]::ReadAllText($output).Contains("`r`n"))) {
    $newline = "`n"
}
$json = ($map | ConvertTo-Json -Depth 8).TrimEnd() -replace '\r?\n', $newline
[System.IO.File]::WriteAllText($output, $json + $newline, [System.Text.UTF8Encoding]::new($true))
Write-Output ("Generated {0} x {1} m dungeon: {2} rooms, {3} walls, {4} ramps, {5} barrels, {6} enemies." -f
    $width, $depth, $rooms.Count, $walls.Count, $ramps.Count, $barrels.Count, $enemies.Count)
