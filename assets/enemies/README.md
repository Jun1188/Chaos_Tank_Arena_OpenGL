# Hover Enemy 에셋 연결

- 원본: Meshy 프로젝트의 최신본 `hover-enemy-v4.glb`를 변환 없이 반입했다.
- 노드 계층: `HoverEnemy` 아래 `Body`, `Cockpit`, `Intake_L`, `Intake_R`, `Sensor`, `Barrel`.
- 좌표 정합: 원본은 `+Z`가 기수·센서·포신 방향이고 최저점이 `y = -0.866`이다. 게임 `TankPose`(`-Z` 전방, 지면 `y = 0`)와 맞물릴 때 Y축 `180°` 회전과 호버 부양 높이(`+1.00m`)를 적용한다.
- 재질·텍스처: 차체·포신은 GLB PBR 기본색을 사용하고 `Sensor_Slit` 재질은 내장 텍스처(`embedded: *0`)를 바인딩한다.
