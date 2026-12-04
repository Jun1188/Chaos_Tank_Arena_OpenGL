param(
    [Parameter(Mandatory = $true)][string]$InputMap,
    [Parameter(Mandatory = $true)][string]$OutputHeader
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
$culture = [System.Globalization.CultureInfo]::InvariantCulture

function Read-Number($value, [string]$label, [double]$minimum, [double]$maximum) {
    if ($null -eq $value -or $value -is [bool] -or $value -isnot [ValueType]) {
        throw "$label must be a JSON number."
    }
    $number = [double]$value
    if ([double]::IsNaN($number) -or [double]::IsInfinity($number) -or
        $number -lt $minimum -or $number -gt $maximum) {
        throw "$label must be between $minimum and $maximum."
    }
    return $number
}

function Float-Literal([double]$number) {
    $text = $number.ToString('0.########', $culture)
    if (!$text.Contains('.')) { $text += '.0' }
    return $text + 'f'
}

function Read-Point($item, [string]$label, [double]$padX = 0, [double]$padZ = 0) {
    $x = Read-Number $item.x "$label.x" (-$halfWidth + $padX) ($halfWidth - $padX)
    $z = Read-Number $item.z "$label.z" (-$halfDepth + $padZ) ($halfDepth - $padZ)
    return (Float-Literal $x) + ', ' + (Float-Literal $z)
}

function Read-Box($item, [string]$label, [string]$depthKey) {
    $w = Read-Number $item.width "$label.width" 0.25 ($halfWidth * 2)
    $d = Read-Number $item.$depthKey "$label.$depthKey" 0.25 ($halfDepth * 2)
    $h = Read-Number $item.height "$label.height" 0.1 24
    return '{' + (Read-Point $item $label ($w / 2) ($d / 2)) + ', ' +
        ((@($w, $d, $h) | ForEach-Object { Float-Literal $_ }) -join ', ') + '}'
}

function Read-Spawn($item, [string]$label) {
    $yaw = Read-Number $item.yaw "$label.yaw" -360 360
    return '{' + (Read-Point $item $label 1.6 1.6) + ', ' + (Float-Literal $yaw) + '}'
}

# Optional enemies[].patrolSpline: { enabled, closed, tension 0..1, samples 2..32 }. Returns the C++ fields
# appended to arena_map::Enemy (splineEnabled, splineClosed, splineTension, splineSamples).
function Read-PatrolSpline($enemy) {
    $enabled = $false
    $closed = $true
    $tension = 0.0
    $samples = 8
    if ($enemy.PSObject.Properties['patrolSpline'] -and $null -ne $enemy.patrolSpline) {
        $spec = $enemy.patrolSpline
        if ($spec -isnot [System.Management.Automation.PSCustomObject]) {
            throw 'enemy.patrolSpline must be an object.'
        }
        if ($spec.PSObject.Properties['enabled']) {
            if ($spec.enabled -isnot [bool]) { throw 'enemy.patrolSpline.enabled must be true or false.' }
            $enabled = $spec.enabled
        }
        if ($spec.PSObject.Properties['closed']) {
            if ($spec.closed -isnot [bool]) { throw 'enemy.patrolSpline.closed must be true or false.' }
            $closed = $spec.closed
        }
        if ($spec.PSObject.Properties['tension']) {
            $tension = Read-Number $spec.tension 'enemy.patrolSpline.tension' 0 1
        }
        if ($spec.PSObject.Properties['samples']) {
            $samples = Read-Number $spec.samples 'enemy.patrolSpline.samples' 2 32
            if ($samples -ne [Math]::Floor($samples)) { throw 'enemy.patrolSpline.samples must be an integer.' }
        }
    }
    $flags = @($enabled, $closed) | ForEach-Object { if ($_) { 'true' } else { 'false' } }
    return ($flags -join ', ') + ', ' + (Float-Literal $tension) + ', ' + ([int]$samples).ToString($culture)
}

function Write-Array([string]$type, [string]$name, [object[]]$rows) {
    $body = ($rows | ForEach-Object { "    $_," }) -join [Environment]::NewLine
    return "inline constexpr std::array<$type, $($rows.Count)> ${name}{{" +
        [Environment]::NewLine + $body + [Environment]::NewLine + '}};'
}

try {
    $map = Get-Content -Raw -Encoding UTF8 -LiteralPath $InputMap | ConvertFrom-Json
    $null = Read-Number $map.version 'version' 1 1
    $width = Read-Number $map.width 'width' 16 320
    $depth = Read-Number $map.depth 'depth' 16 320
    $null = Read-Number $map.cellSize 'cellSize' 0.25 16
    $halfWidth = $width / 2
    $halfDepth = $depth / 2
    $start = Read-Spawn $map.player 'player'
    $hasGoal = 'false'
    $goal = '{}'
    if ($map.PSObject.Properties['goal']) {
        if ($map.goal -isnot [System.Management.Automation.PSCustomObject]) {
            throw 'goal must be an object.'
        }
        $goal = '{' + (Read-Point $map.goal 'goal') + '}'
        $hasGoal = 'true'
    }
    $cover = Read-Box $map.barricade 'barricade' 'depth'
    $walls = @(foreach ($wall in $map.walls) { Read-Box $wall 'wall' 'depth' })
    $ramps = @(foreach ($ramp in $map.ramps) { Read-Box $ramp 'ramp' 'length' })
    $barrels = @(foreach ($barrel in $map.barrels) { '{' + (Read-Point $barrel 'barrel' 0.62 0.62) + '}' })

    $laneMarks = @()
    if ($map.PSObject.Properties['laneMarks']) {
        $laneMarks = @(foreach ($mark in $map.laneMarks) { '{' + (Read-Point $mark 'laneMark') + '}' })
    }
    $patrol = [System.Collections.Generic.List[string]]::new()
    $enemies = @(foreach ($enemy in $map.enemies) {
        $offset = $patrol.Count
        foreach ($waypoint in $enemy.patrol) { $patrol.Add('{' + (Read-Point $waypoint 'patrol') + '}') }
        $enemyType = ''
        if ($enemy.PSObject.Properties['type'] -and $null -ne $enemy.type -and "$($enemy.type)".Length -gt 0) {
            $enemyType = "$($enemy.type)".ToLowerInvariant()
            if ($enemyType -notin @('red', 'heavy', 'hover')) {
                throw "enemy.type must be 'red', 'heavy', or 'hover' (got '$enemyType')."
            }
        }
        $spline = Read-PatrolSpline $enemy
        '{' + (Read-Spawn $enemy 'enemy') + ', ' + $offset + ', ' + ($patrol.Count - $offset) + ', "' + $enemyType + '", ' + $spline + '}'
    })
    if ($enemies.Count -lt 1) { throw 'The map must contain at least one enemy.' }

    $lines = @(
        '#pragma once'
        '// Generated from assets/maps/arena.json.'
        'namespace game::arena_map'
        '{'
        ('inline constexpr float mapWidth = ' + (Float-Literal $width) + ';')
        ('inline constexpr float mapDepth = ' + (Float-Literal $depth) + ';')
        "inline constexpr Spawn player${start};"
        "inline constexpr bool kHasGoal = $hasGoal;"
        "inline constexpr Goal goal${goal};"
        "inline constexpr Box barricade${cover};"
        (Write-Array 'Box' 'walls' $walls)
        (Write-Array 'Ramp' 'ramps' $ramps)
        (Write-Array 'Point' 'barrels' $barrels)
        (Write-Array 'Point' 'laneMarks' $laneMarks)
        (Write-Array 'Point' 'patrol' ($patrol.ToArray()))
        (Write-Array 'Enemy' 'enemies' $enemies)
        '}'
    )
    $output = [System.IO.Path]::GetFullPath($OutputHeader)
    [void][System.IO.Directory]::CreateDirectory([System.IO.Path]::GetDirectoryName($output))
    [System.IO.File]::WriteAllLines($output, [string[]]$lines, [System.Text.UTF8Encoding]::new($true))
}
catch {
    [Console]::Error.WriteLine("$($InputMap): $($_.Exception.Message)")
    exit 1
}
