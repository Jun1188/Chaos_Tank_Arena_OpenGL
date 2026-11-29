# 게임 소품(Props) 에셋 연결

- 원본: Meshy 프로젝트 `game-props/`의 `barrel-intact.glb`, `barrel-damaged.glb`, `projectile-prop.glb`를 반입했다.
- `barrel-intact.glb` / `barrel-damaged.glb`: `Barrel_Root` 아래 통널·뚜껑·철테로 구성되며 로컬 범위는 반지름 약 `0.353`, 높이 `0.0 ~ 0.96`이다. 폭발 전에는 `barrel-intact.glb`, 폭발 후 잔해에는 `barrel-damaged.glb`를 표시한다.
- `projectile-prop.glb`: 로컬 `+Y`(`0.0 ~ 0.347`)가 탄두 전방이며 발사체 속도 벡터 방향으로 정렬해 표시한다.
