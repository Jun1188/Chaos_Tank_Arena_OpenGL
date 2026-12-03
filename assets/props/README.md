# 게임 소품(Props) 에셋 연결

- 원본: Meshy 프로젝트 `game-props/`의 `barrel-intact.glb`, `barrel-damaged.glb`, `projectile-prop.glb`를 반입했다.
- `barrel-intact.glb` / `barrel-damaged.glb`: `Barrel_Root` 아래 통널·뚜껑·철테로 구성되며 로컬 범위는 반지름 약 `0.353`, 높이 `0.0 ~ 0.96`이다. 폭발 전에는 `barrel-intact.glb`, 폭발 후 잔해에는 `barrel-damaged.glb`를 표시한다.
- `projectile-prop.glb`: 로컬 `+Y`(`0.0 ~ 0.347`)가 탄두 전방이며 발사체 속도 벡터 방향으로 정렬해 표시한다.

## 2026-12-03 저폴리 교체

- `barrel-intact.glb`·`barrel-damaged.glb`를 Meshy smart-topology 저폴리 재생성본으로 교체했다. 각각 **메시 1개·재질 1개**(310·477삼각형, 2k 기본색 텍스처 내장)이다. 기존본은 프리미티브 137·재질 28개였다.
- 루트 노드의 scale·translation으로 기존 규약에 맞췄다. 정상형은 지름 `0.706`·높이 `0.0 ~ 0.96`, 파손형은 지름 `0.76`·높이 `0.0 ~ 0.60`이다. 바닥 중앙이 원점이므로 `PreviewRenderer`의 정규화 행렬과 충돌 상자는 바꾸지 않았다.
- 원본 생성물은 `assets/local/meshy/`(Git 제외)에 있다.
