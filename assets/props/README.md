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
- 아직 `PreviewRenderer`·맵 데이터에 연결하지 않았다. 연결은 render 담당과 협의한다(prop 종류 추가, 충돌 상자 대응).
- `hover-enemy-heavy.glb`: 무한궤도 없는 중형 호버 적. Meshy 재생성 → 리메시(2,874 tris)를 거쳤다. 텍스처는 4k PBR 3장을 1k 기본색 1장으로 줄였다(28 MB → 1.6 MB). 금속 0·거칠기 0.8 고정이다. 바닥 중앙이 원점이고 크기는 1.0(X)×0.388(Y)×0.749(Z)이며, 포신은 −X 쪽을 향한다. 적 탱크 대체·추가 여부는 팀과 협의한다.

## 2026-12-04 렌더 연결 (Meshy 2차 8종)

- `render::PropModels`(`src/render/PropModels.*`)가 `render::TexturedModel`로 읽고 `assets/shaders/props/prop.{vs,fs}`(그림자·동적 조명 포함)로 그린다. 경로는 `tmpBoxing::resolveRepoPath`를 써서 저장소 루트와 exe 옆(`build/x64/<Config>`) 모두에서 찾는다.
- 게임은 `shared::BoxModelKind`(`Wall`·`RampDeck`·`Barricade`·`LaneMarker`)로 상자 종류만 알려 주고, 렌더러가 충돌 상자 행렬에 메시를 맞춘다. 파일이 없으면 기존 상자로 그린다.
  - 벽: 높이 6 m 초과는 `wall-fort-module`, 이하는 `wall-cover-module`. 모듈의 길이:높이 비를 유지해 긴 벽은 여러 장 이어 붙인다.
  - 경사로: `ramp-desert`는 양쪽 경사라서 오르막 절반만 클립 평면으로 잘라 데크 경사에 맞춘다(마루 X 45%, 데크 높이 Y 72%는 메시 실측값).
  - 바리케이드·차선 표시: 메시 경계를 상자에 맞춘다. 차선 표시는 1.6×0.06×1.2 m 판이며 화살표가 −Z를 향한다.
- 파편 3종은 `render::PropDebris`가 FX 이벤트에서 생성한다. 나무통 폭발=나무+금속, 탱크 피격=금속, 정적 지형 착탄=콘크리트.
- `hover-enemy-heavy.glb`는 아직 연결하지 않았다(적 대체 여부 팀 협의).
