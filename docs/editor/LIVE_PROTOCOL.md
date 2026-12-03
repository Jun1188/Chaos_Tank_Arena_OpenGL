# Live Editor 프로토콜 v1

게임과 에디터는 **별도 프로세스·별도 창**이다. 둘은 저장소 루트의 `live/` 폴더에 있는 JSON 파일로만 통신한다. 소켓·공유 메모리를 쓰지 않으므로 C++(Chaos Tank Arena)와 Python(윷토체스, pico2d)이 같은 규약을 그대로 구현할 수 있다. `live/`는 실행 산출물이며 Git에서 제외한다.

## 원칙

- **원자적 쓰기:** 쓰는 쪽은 `<name>.json.tmp`에 쓴 뒤 rename(Windows `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING)`, Python `os.replace`)한다. 읽는 쪽은 파싱 실패 시 이전 값을 유지하고 다음 주기에 다시 읽는다.
- **seq 증가:** 모든 파일은 정수 `seq`를 가진다. 읽는 쪽은 `seq`가 마지막으로 처리한 값보다 클 때만 반영한다.
- **주기:** 게임은 `tuning.json`·`commands.json`의 수정 시각을 0.25초마다 확인한다. 게임은 `telemetry.json`을 0.25초마다 쓴다. 에디터는 0.25초마다 `telemetry.json`을 읽는다.
- **게임이 기준:** 조정 가능한 변수 목록(이름·기본값·범위·설명)은 게임이 `telemetry.json`의 `param_defs`로 공개한다. 에디터는 이를 받아 슬라이더를 자동 생성한다. 에디터는 게임 코드를 모른다.
- **UTF-8:** JSON은 BOM 없이 UTF-8로 쓰고, 읽을 때는 앞쪽 BOM을 허용한다.

## 파일

### `live/telemetry.json` (게임 → 에디터)

```json
{
  "protocol": 1, "game": "ChaosTankArena", "seq": 812, "time_sec": 203.0,
  "frame": { "fps": 58.7, "avg_ms": 17.0, "p95_ms": 22.4, "max_ms": 31.0, "physics_ticks": 2, "time_scale": 1.0 },
  "gpu_ms": { "shadow": 1.8, "scene": 6.2, "particles": 0.4, "bloom": 1.1, "hud": 0.2 },
  "counters": { "draw_calls": 4346, "triangles": 512000, "entities": 21 },
  "render": { "debug_view": "none", "wireframe": false, "shadow": true, "bloom": true, "particles": true, "culling": "none" },
  "param_defs": [
    { "name": "camera.radius", "group": "Camera", "value": 12.0, "default": 12.0, "min": 6.0, "max": 20.0, "desc": "궤도 반경" }
  ],
  "curves": [
    { "name": "flip.settle", "kind": "smoothstep", "duration": 0.85, "rate": 0.0, "max_rate": 6.0 }
  ],
  "entities": [
    { "id": 1, "kind": "player", "pos": [0, 0, 30], "yaw": 0.0, "hp": 100, "alive": true, "state": "ground" }
  ],
  "ai": [
    { "id": 3, "mode": "Chase", "node": "attack/chase" }
  ],
  "log": ["map reloaded"]
}
```

- `gpu_ms`는 `glQueryCounter(GL_TIMESTAMP)` 쌍으로 잰 패스별 GPU 시간이다. 측정하지 않은 패스는 키를 생략한다.
- `curves.kind`: `linear`, `smoothstep`, `smootherstep`, `exp_decay`(rate=k, `1-exp(-k t)`), `cubic_out`, `spring`(rate=ω). 에디터는 이 정의로 곡선을 그려 미리 보여준다.
- `entities.state`: `ground` · `air` · `flipped` · `recovering` · `dead` 중 하나.
- 소품(`kind`: `drum` · `barricade`)도 `entities`에 포함된다. drum의 `state`에는 `primed`가 추가된다.
- `selected`: 게임이 현재 선택한 개체 id(없으면 0). `spawn_entity`로 만든 개체는 자동 선택된다.
- 개체 편집 규칙: `move_entity`는 x·z를 주행 범위로 자르고 y를 지면에 맞춘다. 탱크는 HP·방향을 유지한다. 플레이어와 바리케이드는 제거할 수 없다.

### `live/tuning.json` (에디터 → 게임)

```json
{ "protocol": 1, "seq": 17, "params": { "camera.radius": 13.5, "flip.settle.duration": 1.0 } }
```

- 게임은 알고 있는 이름만 적용하고 `[min, max]`로 자른다. 모르는 이름은 `log`에 한 번 남기고 무시한다.
- 곡선 조정은 `<curve>.duration`, `<curve>.rate`, `<curve>.max_rate`, `<curve>.kind` 이름으로 보낸다.

### `live/commands.json` (에디터 → 게임)

```json
{ "protocol": 1, "seq": 9, "commands": [ { "op": "set_debug_view", "value": "depth" } ] }
```

| op | 인자 | 동작 |
|---|---|---|
| `pause` / `resume` / `step` | – | 시뮬레이션 일시정지·재개·한 틱 |
| `set_time_scale` | `value` | 시간 배율 |
| `set_debug_view` | `value`: `none` · `depth` · `overdraw` · `normals` · `shadowmap` | 픽셀 단위 디버그 화면 |
| `set_render_flag` | `key`: `wireframe` · `shadow` · `bloom` · `particles`, `value`: bool | 패스 켜기·끄기 |
| `select_entity` | `id` | 선택 표시(F1 경로 강조) |
| `move_entity` | `id`, `pos` | 개체 위치 이동 |
| `spawn_entity` | `kind`(`enemy` · `drum`), `pos` | 개체 생성 |
| `remove_entity` | `id` | 개체 제거 |
| `reload_bt` | – | `assets/ai/enemy_bt.json` 다시 읽기 |
| `reload_map` | – | `assets/maps/arena.json` 다시 읽기(지원하는 게임만) |
| `reset_params` | – | 모든 조정값을 기본값으로 |

### `assets/ai/<name>_bt.json` (BT 정의, Git 추적)

```json
{
  "protocol": 1, "name": "enemy",
  "root": { "type": "selector", "children": [
    { "type": "sequence", "name": "recover", "children": [
      { "type": "condition", "check": "tilted_or_airborne", "params": { "up_y_min": 0.88, "hold_sec": 0.25 } },
      { "type": "action", "do": "halt" } ] },
    { "type": "sequence", "name": "attack", "children": [
      { "type": "condition", "check": "target_visible", "params": { "memory_sec": 7.5 } },
      { "type": "action", "do": "strafe_and_fire", "params": { "strafe_rate": 1.45, "approach": 0.85, "retreat": -0.65 } } ] },
    { "type": "action", "name": "patrol", "do": "patrol" } ] }
}
```

- 노드 `type`: `selector`, `sequence`, `condition`, `action`, `inverter`. 각 노드는 선택적 `enabled`(기본 true)와 `params`를 가진다.
- 게임은 아는 `check`/`do`만 실행한다. 에디터는 트리 편집(순서 변경·활성 끄기·params 수정)과 저장 후 `reload_bt` 전송을 제공한다.
#### Chaos 게임 구현 (`src/game/EnemyBt.*`, `EnemyEntity::tickBrain`)

- 매 틱 성공/실패로 트리를 다시 평가한다(running 상태 없음). `enabled: false` 노드는 실패로 처리한다. 모르는 `check`/`do`도 실패로 처리하며, 불러올 때 경고를 남긴다.
- 파일이 없거나 형식이 틀리면 직전 트리를 유지한다. 처음 쓸 때 파일이 없으면 기존 하드코딩 우선순위와 같은 내장 트리를 쓴다.
- 텔레메트리 `ai.node`는 성공한 action의 경로다. 경로 조각은 `name`, 없으면 `do`/`check`이다. 예: `attack/engage/strafe_and_fire`.

| 종류 | 키 | params(기본값) |
|---|---|---|
| check | `tilted_or_airborne` | `up_y_min` 0.88, `hold_sec` 0.25 (첫 노드 값이 회복 유지 시간에도 쓰인다) |
| check | `target_visible` | `range` 58, `memory_sec` 7.5 (보이면 마지막 위치를 기억) |
| check | `target_alive` | – |
| action | `halt` | – (Recovery) |
| action | `hazard_shot` | `trigger_radius` 8, `aim_dot` 0.955 (플레이어 근처 드럼이 조준선에 있을 때만 성공) |
| action | `strafe_and_fire` | `strafe_rate` 1.45, `strafe` 0.65, `approach` 0.85, `retreat` -0.65, `far` 26, `near` 14, `aim_dot` 0.965 |
| action | `chase` | `arrive_dist` 2.4 (기억이 남아 있을 때만 성공) |
| action | `patrol` | `arrive_dist` 2.0, `scan_amp` 3.2 (항상 성공) |

### 맵 (`assets/maps/arena.json`)

기존 맵 에디터와 같은 스키마를 쓴다. 에디터의 맵 패널은 평면도에서 벽·경사로·적·나무통·시작점을 배치하고 같은 파일에 저장한다. 게임이 `reload_map`을 지원하지 않으면 다음 빌드에 반영된다.

Chaos 게임 구현(`src/game/MapData.*`): 시작할 때는 빌드에 포함된 맵을 쓴다. `reload_map`을 받으면 파일을 `tools/Generate-ArenaMap.ps1`과 같은 범위 규칙으로 검증한다. 통과하면 `ArenaScene::reset`으로 라운드를 다시 시작하고, 실패하면 기존 맵을 유지한 채 사유를 `log`에 남긴다. 에디터에서 일시정지 중이면 재시작 알림(입력·시간·카메라 초기화)은 다음 물리 틱에 처리된다.

## 공용 구현 단위

| 단위 | 언어 독립 여부 | 설명 |
|---|---|---|
| 프로토콜 명세(이 문서)·JSON 예제 | 공용 | 두 프로젝트가 그대로 사용 |
| 에디터 앱(ImGui) | 공용 가능 | 게임 이름은 `telemetry.game`으로만 구분. 맵 패널만 게임별 플러그인 |
| 게임 측 LiveLink | 언어별 | C++ `game::LiveLink`, Python `live_link.py`(같은 동작) |
| BT 해석기 | 언어별 | 같은 JSON 노드 규약 |
