<#
.SYNOPSIS
    Writes the Chaos Tank Arena dungeon using Windows PowerShell 5.1 or later.
.PARAMETER OutputMap
    Destination JSON path. Defaults to assets/maps/arena.json in this repository.
.PARAMETER Seed
    Seed for room dimensions and barrel positions. Defaults to 4817.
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
$corridorWallHeight = 10.0
$random = [System.Random]::new($Seed)
$walls = [System.Collections.Generic.List[object]]::new()
$laneMarks = [System.Collections.Generic.List[object]]::new()
$corridors = [System.Collections.Generic.List[object]]::new()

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
    Add-Wall $true ($sign * ($halfDepth - $halfWall)) (-$halfWidth) $halfWidth 13.0
    Add-Wall $false ($sign * ($halfWidth - $halfWall)) (-$halfDepth) $halfDepth 13.0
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
            # Consume the original height draw to preserve seeded room and barrel positions.
            Height = $( $null = $random.Next(10, 13); 10.0 )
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
        $corridors.Add([pscustomobject]@{ AlongX = $true; X = ($start + $end) / 2; Z = $from.Z; Length = $end - $start; Index = $i })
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
        $corridors.Add([pscustomobject]@{ AlongX = $false; X = $from.X; Z = ($start + $end) / 2; Length = $end - $start; Index = $i })
        $laneMarks.Add([ordered]@{ x = $from.X; z = ($start + $end) / 2 })
    }
}

foreach ($room in $rooms) {
    Add-RoomSide $true ($room.Z - $room.HalfDepth) $room.X $room.HalfWidth ($room.Doors -contains 'North') $room.Height
    Add-RoomSide $true ($room.Z + $room.HalfDepth) $room.X $room.HalfWidth ($room.Doors -contains 'South') $room.Height
    Add-RoomSide $false ($room.X - $room.HalfWidth) $room.Z $room.HalfDepth ($room.Doors -contains 'West') $room.Height
    Add-RoomSide $false ($room.X + $room.HalfWidth) $room.Z $room.HalfDepth ($room.Doors -contains 'East') $room.Height
}

$startRoom = $rooms[0]
$goalRoom = $rooms[-1]
$enemyTypes = @('red', 'heavy', 'hover')
# The four largest non-start rooms receive a second, opposite-corner spawn.
$largeRooms = @(1..($rooms.Count - 1) | Sort-Object @{ Expression = { $rooms[$_].HalfWidth * $rooms[$_].HalfDepth }; Descending = $true }, @{ Expression = { $_ } } | Select-Object -First 4)
$enemyIndex = 0
$enemies = @(for ($i = 1; $i -lt $rooms.Count; ++$i) {
    $room = $rooms[$i]
    $patrol = @(
        [ordered]@{ x = $room.X - 10; z = $room.Z + 8 }
        [ordered]@{ x = $room.X + 10; z = $room.Z + 8 }
        [ordered]@{ x = $room.X + 10; z = $room.Z - 8 }
        [ordered]@{ x = $room.X - 10; z = $room.Z - 8 }
    )
    $count = if ($largeRooms -contains $i) { 2 } else { 1 }
    for ($slot = 0; $slot -lt $count; ++$slot) {
        $entryIndex = (($i - 1) + 2 * $slot) % $patrol.Count
        $entry = $patrol[$entryIndex]
        $next = $patrol[($entryIndex + 1) % $patrol.Count]
        $yaw = [Math]::Atan2(($entry.x - $next.x), ($entry.z - $next.z)) * 180 / [Math]::PI
        $enemy = [ordered]@{
            x = $entry.x; z = $entry.z; yaw = $yaw; type = $enemyTypes[$enemyIndex % $enemyTypes.Count]; patrol = $patrol
        }
        if ($enemy.type -eq 'hover') {
            $enemy['patrolSpline'] = [ordered]@{ enabled = $true; closed = $true; tension = 0; samples = 8 }
        }
        $enemy
        ++$enemyIndex
    }
})

# Patrol the three longest corridors; inset every corner from the wall faces.
$longCorridors = @($corridors | Sort-Object @{ Expression = { $_.Length }; Descending = $true }, Index | Select-Object -First 3)
$corridorTypes = @('red', 'heavy', 'red')
for ($i = 0; $i -lt $longCorridors.Count; ++$i) {
    $corridor = $longCorridors[$i]
    $reach = $corridor.Length / 2 - 3
    $dx = if ($corridor.AlongX) { $reach } else { 2 }
    $dz = if ($corridor.AlongX) { 2 } else { $reach }
    $patrol = @(
        [ordered]@{ x = $corridor.X - $dx; z = $corridor.Z + $dz }
        [ordered]@{ x = $corridor.X + $dx; z = $corridor.Z + $dz }
        [ordered]@{ x = $corridor.X + $dx; z = $corridor.Z - $dz }
        [ordered]@{ x = $corridor.X - $dx; z = $corridor.Z - $dz }
    )
    $entry = $patrol[0]
    $next = $patrol[1]
    $yaw = [Math]::Atan2(($entry.x - $next.x), ($entry.z - $next.z)) * 180 / [Math]::PI
    $enemies += [ordered]@{
        x = $entry.x; z = $entry.z; yaw = $yaw; type = $corridorTypes[$i]; patrol = $patrol
    }
}

# Trickshot ramps: one per room, met right after entering. Ramps rise toward -Z (north), so each sits in
# the south half on the entry side with its low end facing the south wall, clear of the enemy patrol
# loop (|dx| <= 10, |dz| <= 8) and of the entry lane (|dz| <= 6 from a side door).
$rampWidth = 7
$rampSides = @{}
$ramps = @(for ($i = 0; $i -lt $rooms.Count; ++$i) {
    $room = $rooms[$i]
    $southFace = $room.Z + $room.HalfDepth - $halfWall
    if ($i -gt 0 -and $rooms[$i - 1].Z -ne $room.Z) {
        # Entered through the south door heading north: a long ramp beside the lane, low end 3 m
        # inside the door, 2.5 m east of the patrol loop.
        $side = 1
        $x = $room.X + 12.5 + $rampWidth / 2
        $length = 14
        $height = 3.6
        $highEnd = $southFace - 3 - $length
    }
    else {
        # Entered from the west or east (the start room uses its exit side): near that wall, its high end
        # 1 m south of the entry lane so it never blocks the door; the run-up from the south wall is
        # HalfDepth - 20.25 m (4.75 to 7.75 m).
        $side = if ($i -eq 0) { 1 } elseif ($rooms[$i - 1].X -lt $room.X) { -1 } else { 1 }
        $x = $room.X + $side * ($room.HalfWidth - $halfWall - 4 - $rampWidth / 2)
        $length = 12
        $height = 3.4
        $highEnd = $room.Z + $halfDoor + 1
    }
    $rampSides[$i] = $side
    [ordered]@{ x = $x; z = $highEnd + $length / 2; width = $rampWidth; length = $length; height = $height }
})
# Keep props outside the patrol loops and away from the door approaches. The barrel on a room's ramp
# side moves to the mirrored spot in the north half (same seeded draws, so the other barrel keeps its place).
$barrels = @(for ($i = 1; $i -lt $rooms.Count; ++$i) {
    $room = $rooms[$i]
    $westX = $random.Next(19, 23); $westZ = $random.Next(12, 17)
    $west = [ordered]@{ x = $room.X - $westX; z = $room.Z + $westZ }
    $eastX = $random.Next(18, 22); $eastZ = $random.Next(13, 18)
    $east = [ordered]@{ x = $room.X + $eastX; z = $room.Z + $eastZ }
    if ($rampSides[$i] -lt 0) { $west.z = $room.Z - $westZ } else { $east.z = $room.Z - $eastZ }
    $west
    $east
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
