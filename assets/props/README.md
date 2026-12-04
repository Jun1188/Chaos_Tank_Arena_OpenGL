# 게임 소품(Props) 에셋 연결

- 원본: Meshy 프로젝트 `game-props/`의 `barrel-intact.glb`, `barrel-damaged.glb`, `projectile-prop.glb`를 반입했다.
- `barrel-intact.glb` / `barrel-damaged.glb`: `Barrel_Root` 아래 통널·뚜껑·철테로 구성되며 로컬 범위는 반지름 약 `0.353`, 높이 `0.0 ~ 0.96`이다. 폭발 전에는 `barrel-intact.glb`, 폭발 후 잔해에는 `barrel-damaged.glb`를 표시한다.
- `projectile-prop.glb`: 로컬 `+Y`(`0.0 ~ 0.347`)가 탄두 전방이며 발사체 속도 벡터 방향으로 정렬해 표시한다.

## 2026-12-03 저폴리 교체

- `barrel-intact.glb`·`barrel-damaged.glb`를 Meshy smart-topology 저폴리 재생성본으로 교체했다. 각각 **메시 1개·재질 1개**(310·477삼각형, 2k 기본색 텍스처 내장)이다. 기존본은 프리미티브 137·재질 28개였다.
- 루트 노드의 scale·translation으로 기존 규약에 맞췄다. 정상형은 지름 `0.706`·높이 `0.0 ~ 0.96`, 파손형은 지름 `0.76`·높이 `0.0 ~ 0.60`이다. 바닥 중앙이 원점이므로 `PreviewRenderer`의 정규화 행렬과 충돌 상자는 바꾸지 않았다.
- 원본 생성물은 `assets/local/meshy/`(Git 제외)에 있다.

## 2026-12-03 맵·잔해 소품 반입 (Meshy 2차, 코드 미연결)

- 모두 Meshy smart-topology 저폴리(메시 1·재질 1·2k 기본색 텍스처)이며 중립 색 재텍스처본이다. 원본은 `assets/local/meshy-r2/`(Git 제외)에 있다.
- 정규화: 루트 노드 scale·translation만 썼다. 가로(X·Z) 중 긴 변이 `1.0`이고 균일 배율이다. 렌더러에서 충돌 상자 크기에 맞춰 다시 배율을 준다.
  - 구조물: 바닥 중앙이 원점(`Y 0 ~ 높이`). 해당 파일은 `barricade-desert`(1.0×0.41×0.375, 822 tris), `ramp-desert`(1.0×0.34×0.514, 500), `wall-cover-module`(1.0×0.467×0.765, 554), `wall-fort-module`(1.0×0.642×0.494, 588), `lane-marker-chevron`(0.833×0.153×1.0, 156, 화살표가 +Z 쪽).
  - 잔해: 상자 중심이 원점(회전 파편용). 해당 파일은 `debris-wood`(1.0×0.191×0.35, 109), `debris-concrete`(1.0×0.706×0.824, 122), `debris-metal`(1.0×1.0×0.153, 122).
- ~~아직 `PreviewRenderer`·맵 데이터에 연결하지 않았다.~~ → 2026-12-03 아래 절에서 연결했다.
- `hover-enemy-heavy.glb`: 무한궤도 없는 중형 호버 적. Meshy 재생성 → 리메시(2,874 tris)를 거쳤다. 텍스처는 4k PBR 3장을 1k 기본색 1장으로 줄였다(28 MB → 1.6 MB). 금속 0·거칠기 0.8 고정이다. 바닥 중앙이 원점이고 크기는 1.0(X)×0.388(Y)×0.749(Z)이며, 포신은 −X 쪽을 향한다. 적 탱크 대체·추가 여부는 팀과 협의한다.

## 2026-12-03 맵 소품 렌더러 연결 (브랜치 `game/cp09-camera-knockback-assets`)

- `shared::BoxModelKind`에 `WallFort`·`WallCover`·`Barricade`·`Ramp`·`RampPart`·`LaneMarker`를 추가했다. 게임은 충돌 상자(단위 큐브 → 월드) 행렬과 종류만 넘기고, `PreviewRenderer`가 모델을 고른다.
- 벽: 높이 6 m 초과(외곽 8 m)는 `wall-fort-module`, 나머지는 `wall-cover-module`. 긴 축을 따라 모듈을 타일링한다(구간 길이 = 높이×0.75/1.1, 2.4~6 m). 충돌은 기존 OBB 그대로다.
- 바리케이드: `barricade-desert`를 물리 OBB에 맞춘다.
- 경사로: `ramp-desert`는 +X로 오르므로 Y 90° 회전해 게임 경사로(−Z 상승)에 맞춘다. 모델 정점이 길이의 약 80%에 있어서 발판 길이의 25%만큼 뒤로 더 그린다. 모델이 로드되면 기존 상판·지지대 박스는 숨긴다.
- 차선 표시: 선 2개 대신 `lane-marker-chevron`(Y 180° 회전, −Z 방향) 납작 데칼. 모델이 없으면 평평한 색 박스다.
- 모델 파일이 없거나 로드에 실패하면 기존 색 박스로 돌아간다(콘솔 `prop missing`).
- 잔해 3종(`debris-*`)과 `hover-enemy-heavy`는 아직 쓰지 않는다. 잔해는 파편 시뮬레이션, 중형 호버 적은 포탑·포신 노드가 없어 리그 연결이 필요하다.

## 2026-12-03 파편·중형 호버 적 연결

- **드럼 폭발 파편 (`debris-wood`, `debris-concrete`, `debris-metal`)**: `shared::BoxModelKind`에 `DebrisWood`·`DebrisConcrete`·`DebrisMetal`을 추가했다. `ArenaScene::explodeDrum`에서 드럼 중심에 6~8개 파편(나무·금속 위주, 일부 콘크리트, 크기 0.35~0.70 m, 최대 48개 풀)을 생성하고 `fixedUpdate`에서 중력(15.5)·지면 반발(0.3)·마찰로 시뮬레이션한 뒤 수명 3.5초 중 마지막 0.5초 동안 축소해 소멸시킨다(시각 전용, 충돌·카메라 차단 제외, `reset()` 시 초기화). `PreviewRenderer`는 중심 피벗 정규화(`1 / dims`, Y 이동 없음)로 로드하며 모델 누락 시 색 박스로 폴백한다.
- **중형 호버 적 (`hover-enemy-heavy.glb`)**: `shared::TankModelKind::HoverEnemyHeavy`를 추가해 `buildFrame`에서 홀수 인덱스 적에게 배치했다(게임플레이 `TankSpec`은 기존 호버 적과 동일). `PreviewRenderer`에서 Y축 −90° 회전(−X 포신 → −Z 전방)과 균일 배율(3.4)을 적용해 정적 프롭으로 로드하고, `bodyOBB` 바닥 중앙 위치와 `turretWorld` 회전(조준 방향 추종)으로 불투명·줌 고스트·그림자 패스에 그린다. `SandTankModel::drawStatic`에 선택적 `redOverlayAlpha`를 추가해 피격·선택 붉은 오버레이를 지원하며, 모델 준비 시 `tankFallback` 박스를 숨긴다.

## 2026-12-03 바닥 타일 (Meshy 3차)

- `floor-tile-desert.glb`: 사암 판석. text-to-3d 후 리메시(400 tris). 기본 색 텍스처만 1K JPEG로 남기고(36 MB → 191 KB) 금속 0·거칠기 0.85로 고정했다. 텍스처를 휘도×모래색(1.0,0.86,0.66) 단색으로 재착색했다. 바닥 중앙이 원점이고 크기는 1.0(X)×0.158(Y)×0.962(Z)다.
- `PreviewRenderer`가 바닥 슬래브 윗면에 8 m 간격으로 0.35 m 두께로 깔며, 타일 회전 없이 같은 방향으로 배치한다. 모델이 없으면 기존 박스 바닥이다.
- 원본은 `assets/local/meshy-r3/`(Git 제외)에 있다. 1차 프롬프트("flat desert arena floor tile …")는 비행기가 나와 버렸다.

## 2026-12-04 렌더 쪽 파편 연결 (main 병합 후)

- 맵 소품(벽·경사로·바리케이드·차선 표시·바닥 타일)은 위 `PreviewRenderer`의 `SandTankModel` 경로를 그대로 쓴다. 렌더 브랜치에서 따로 만든 `render::PropModels` 맵 소품 경로(`Wall`·`RampDeck` 종류)는 병합 때 빼서 같은 소품을 두 번 그리지 않게 했다.
- `render::PropModels`(`assets/shaders/props/prop.{vs,fs}`, 그림자·동적 조명)는 날아가는 파편용으로만 남는다. `render::PropDebris`가 FX 이벤트에서 파편을 만든다. 탱크 피격=금속, 정적 지형 착탄=콘크리트.
- 나무통 폭발 파편은 게임 쪽 `ArenaScene::explodeDrum`이 만든다. 렌더 쪽에서는 나무통 파편을 따로 만들지 않는다.
