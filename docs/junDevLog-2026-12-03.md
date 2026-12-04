# 변준영 개발 로그 — 2026-12-03 (CP09)

브랜치: `game/cp09-camera-knockback-assets` (main `57dddf7`에서 분기)

## 1. 카메라 — 플레이어가 화면 밖으로 빠지는 문제
- 증상: 폭발·피격 반동으로 플레이어가 카메라 옆·뒤로 가면 화면에서 사라짐. 마우스를 끝까지 올리면 외곽만 비춤.
- `stepFollowSpline`에 `horizon`·`maxLag` 인자 추가. 평상시 0.30 s / 2.2 m(기존 0.38 s / 3.5 m), 반동 비행 중 0.20 s / 1.1 m.
- `game::keepSubjectInFrame` 추가: 시선 방향을 최소 회전해 플레이어가 화면 중심에서 좌우 0.40 rad, 상하 0.24 rad 안에 있게 한다. 넓은 뷰 렌더(`presentArenaCamera`)와 발사 기준 시선(`mainCamLookAt`) 모두에 적용해 조준점과 화면이 일치한다.
- 마우스 pitch 상한 0.34 → 0.26, 프레이밍 한계 이상은 누적하지 않음(되돌릴 때 즉시 반응).
- 우클릭 줌: 서브 카메라 추적 속도 3.0/2.6 → 6.5/5.0. 줌 시선은 기존대로 잠근 적을 향하므로 적과 날아가는 플레이어를 함께 담는다.
- 흔들림은 필요한 순간에만: 플레이어 피격 0.60, 근처 폭발(11 m 이내, 거리² 감쇠, 최대 0.55), 폭발 점프 0.22×scale, 강착지(하강 7.5 m/s 초과) 0.25. 발사는 위치 흔들림 없이 렌즈 킥(0.35)만. 진동 주파수 41/53 Hz → 19~37 Hz 혼합으로 잔떨림 제거, 감쇠는 조금 더 빠르게.
- 대시 속도감은 흔들림 대신 FOV 확장(최대 +8°, 부드러운 보간)으로 표현.

## 2. Shift 대시
- `boostSpeedMultiplier` 2.15 → 2.85, `boostInRate` 7 → 11.
- 잔상: 기록 0.16 s → 0.26 s, 대시 중 6장(0.03~0.20 s), 불투명도 최대 0.42, 청색 틴트. 대시 중에는 조작 입력이 줄어도 잔상 유지.

## 3. 과장 코믹 넉백
- `TankEntity::applyComicLaunch` 추가: 속도를 덮어써(누적 없음) 높은 포물선 + 한 축 텀블 1회. 비행 초반 공중 조작·부스트 잠금, 비행 중 접촉 토크 무시(잔떨림 제거).
- 플레이어 피격: 수평 15.5, 상승 14.5, 텀블 2.6 rad/s, 잠금 0.75 s (기존: 지렛대 충격량 21 + 상승 10.5, 회전 최대 20 rad/s).
- 드럼통 폭발(플레이어): 반경 가장자리도 55% 이상 → 수평 최대 19, 상승 최대 17(상한 17.5), 텀블 3.1, 잠금 0.9 s. 적은 기존 블라스트 유지.

## 4. 맵 간격 확대
- `assets/maps/arena.json` 좌표 ×1.3. 벽은 긴 축 길이도 ×1.3(게이트·통로 폭 비율 유지), 두께·높이·경사로 크기는 유지. 외곽 57.2 × 101.4 m, 맵 depth 96 → 112.

## 5. Meshy 에셋 연결
- `assets/props/README.md` 2026-12-03 절 참고. 벽·바리케이드·경사로·차선 표시를 렌더러에 연결했다. `src/shared/RenderBridge.h` 공용 헤더를 바꿨으므로 재성 PR 검토 대상.

## 사용자 확인 필요 (빌드·실행 미수행)
1. 빌드 후 콘솔에 `prop missing` 없이 벽·경사로·바리케이드·차선 모델이 보이는지.
2. 적 탄에 맞거나 드럼통 옆에서 폭발 시 크게 뒤로 떠서 날아가고, 카메라가 플레이어를 놓치지 않는지.
3. 마우스를 위·옆 끝까지 돌려도 플레이어가 화면에 남는지, 우클릭 줌에서 적이 화면에 잡히는지.
4. Shift 대시 속도·잔상·FOV가 과하지 않은지. 경사로 모델 정점과 실제 발판 끝이 맞는지.

## 6. 2차 요청 반영
- 대시 슬로우: `ArenaScene::timeScale()`이 부스트 비율에 따라 최대 0.82배(트릭샷 슬로우와 min).
- 과장 차체 회전: 선회 속도 10→14 rad/s, 선회 뱅크(최대 0.30 rad, 대시 시 1.6배), 대시 숙임 0.07→0.16, 텀블 피격 3.8·폭발 4.6, 경사로 이륙 회전 0.8→1.7. 카메라는 조준 yaw만 따르고, 흔들림의 롤 성분은 제거해 수평선 고정.
- 배치 축소: 적 6→4, 통나무 14→9. 맵 추가 확대 ×1.25(외곽 71.5×126.75 m, depth 136).
- 벽타기: 넉백 비행 중 조작 방향으로 벽에 닿으면 벽면을 따라 최소 14 m/s로 달림(최대 1.4 s, 초반 상승 후 1/4 중력). 입력 해제·접촉 상실·시간 초과 시 벽 반대로 튕겨 나가며 회전(`TankEntity::updateWallRide`).
- agy 위임: 드럼통 파편 3종 시뮬레이션·렌더, 중형 호버 적(홀수 인덱스 적) 모델 연결.
- 바닥: Meshy 사막 바닥 타일(`assets/props/floor-tile-desert.glb`)을 8 m 간격으로 깔고, 텍스처를 휘도×모래색(1.0, 0.86, 0.66) 단색으로 재착색한 뒤 타일 회전 없이 같은 방향으로 배치.
- VFX는 렌더 담당 영역이라 `docs/reports/vfx-meshy-handoff-2026-12-03.md`로 인계.

## 7. 후속 보정 (중형 적 스펙·바닥 단색화·VFX 정리)
- 중형 적 스펙·모델 일치: `makeArenaHeavyEnemySpec`(샌드탱크 1.35배, 지상 탱크 스펙, `comicManeuvers=false`, HP 110·피해 14·재장전 2.8 s)을 적용하고 `EnemyEntity::heavy` 플래그로 스폰과 그리기 모델(`HoverEnemyHeavy`)을 일치시킴. `PreviewRenderer` 중형 적 모델 배율 `4.6` (`kHeavyHoverScale = 4.6f`).
- 바닥 단색화: `assets/props/floor-tile-desert.glb` 텍스처를 휘도×모래색`(1.0, 0.86, 0.66)` 단색으로 재착색하고 타일 회전 없이 같은 방향으로 배치.
- 폭발 색·VFX 텍스처 재착색: 폭발 버스트 색을 단일 주황`(1.0, 0.50, 0.12)`으로 통일하고, `assets/vfx/explosion-fireball.glb`·`shock-ring.glb`(1K JPEG, 금속 0·거칠기 0.85) 텍스처를 단일 주황으로 재착색. `tmpBoxing` 임시 렌더러에서 `ExplosionCore`·`ShockRing`으로 표시.
- 충격파 링 눕힘: `assets/vfx/shock-ring.glb`가 XY 평면에 세워져 있어(`1.0 × 0.8072 × 0.45`, 바닥 `y=0`), `PreviewRenderer` 로드 시 중심`(0, 0.4036, 0)` 기준 X축 `−90°` 회전 후 바닥 `y=0` 평행이동을 적용하고 `kShockRingDims`를 `{1.0f, 0.45f, 0.8072f}`로 맞춰 `unitCubeFromProp`에서 XZ가 1:1 원형으로 보이게 함.

## 8. 바닥 패럴랙스
- **바닥 패럴랙스 매핑(POM)**: `src/render`는 `assets/tanks/tank.vs`·`tank.fs`를 사용하지 않으므로(임시 렌더러 전용) `assets/tanks/tank.fs`에 `u_ParallaxEnabled`·`u_CameraPos` 분기를 추가하고, `PreviewRenderer`의 `floorTileModel_`에서만 활성화했다(`ShadowMap::InDepthPass()` 중과 다른 모든 모델은 비활성). 별도 높이맵 없이 기본색 텍스처의 휘도(`dot(rgb, vec3(0.299, 0.587, 0.114))`)를 높이로 사용하며(밝을수록 높음), 프래그먼트 셰이더에서 `dFdx`/`dFdy`(위치·UV)로 TBN을 구성해 시야각 가변 레이어 POM(`textureGrad` + 마지막 두 레이어 선형 보간)과 높이 기울기 기반 노멀 교란을 적용한다.
  - 상수 (`assets/tanks/tank.fs`): `kParallaxHeightScale = 0.035`, `kParallaxMinLayers = 8.0`, `kParallaxMaxLayers = 24.0`, `kParallaxNormalStrength = 1.6`.
- 풀 8방향 빌보드(임포스터)는 사용자 결정으로 취소되어 제거했다.

## 9. 바닥 전용 에셋·적 적색 통일·성능
- **전용 바닥 평면 + POM 셰이더 (`assets/tmpBoxing/floor.vs`·`floor.fs`, `PreviewRenderer`)**:
  - 기존 `floor-tile-desert.glb` 8 m 간격 타일링(약 204타일 × 메인/그림자 2패스)과 `tank.fs`의 `u_ParallaxEnabled` POM 분기, `SandTankModel::setParallaxEnabled`를 제거해 `tank.fs`를 커밋 `c8501f5` 기준 라이팅 구조로 정리했다.
  - `FloorTile` 슬래브 윗면을 단일 평면(2삼각형)으로 그리고, `assets/textures/floor-sand-albedo.jpg`(RGBA8)와 `floor-sand-height.jpg`(R8, 밝을수록 높음)를 `GL_REPEAT` + 밉맵 + 이방성 필터링(최대 8×, 지원 시)으로 바인딩한다.
  - UV는 `WorldPos.xz / kFloorTexWorldSize`(6 m), 고정 평면 탄젠트 공간(`T=+X, B=+Z, N=+Y`)에서 시야각 가변 8~32레이어 POM(`kFloorParallaxScale = 0.04`)과 중앙차분 높이 기울기 노멀(`kFloorNormalStrength = 2.0`)을 계산한다.
  - 텍스처는 좌우·상하 가장자리 이음매가 없으나 1024² 원본 내부가 2×2로 반복되어 있어, POM 루프 밖에서 회전·저주파 밉맵(LOD 4) 변조(`kFloorMacroScale = 0.23`, `kFloorMacroStrength = 0.16`)로 주기 반복감을 완화한다.
  - POM으로 이동한 깊이·UV만큼 월드 좌표를 보정한 위치로 `u_LightSpaceMatrix` 그림자 조회(`kFloorShadowBias = 0.0008`, `[render:shadow]`·`[render:dynamiclight]` 블록 및 주광/앰비언트/감마 2.2를 `tank.fs`와 일치)를 수행한다. 슬래브 옆면 두께는 기존 박스를 상단 0.02 m 낮춰 Z-파이팅 없이 유지했다.
- **적 탱크 외형·스펙 통일 (`ArenaScene`, `SandTankModel`, `tank.fs`, `RenderBridge.h`)**:
  - 모든 적(일반·중형)을 `TankModelKind::SandTank`로 통일하고 `PreviewRenderer`에서 미사용 `hover-enemy-v4.glb`·`hover-enemy-heavy.glb` 로드를 제거했다(`RenderBridge.h` enum 값은 호환을 위해 유지).
  - `tank.fs`에 `u_RecolorMode` 유니폼(휘도×목표색 sRGB→선형 변환)을 추가하고 `PreviewTankItem`에 `modelScale`·`recolorByLuminance`를 추가해, 적은 `kEnemyHullColor = {0.78f, 0.16f, 0.12f}` 리컬러 모드로 그리며 `redOverlayAlpha`(피격·선택 오버레이)와 독립적으로 동작한다.
  - 일반 적 스펙(`makeArenaEnemySpec`)을 `makeSandTankSpec()` 기반 지상 탱크(`comicManeuvers=false`, 이동속도 6.2, HP 75, 피해 10, 쿨다운 2.4 s)로 교체하고, 중형 적(`kHeavyEnemyScale = 1.35f`)은 `SandTankModel::drawInBatch`에서 `bodyWorld`/`turretWorld`/`barrelWorld`에 균일 1.35배를 적용해 물리 스펙·그림자와 일치시켰다.
- **성능 최적화 (`PreviewRenderer`, `SandTankModel`, `ArenaScene`, `GameHud`)**:
  - 바닥 GLB 204타일 × 2패스(408 드로우콜) → 전용 평면 1 드로우콜(그림자 패스 바닥 제외).
  - `SandTankModel`·`PreviewRenderer`(기본/섀도박스/투명/바닥 셰이더)·`GameHud`의 모든 `glGetUniformLocation` 호출을 초기화 시 1회 캐싱하고, `SandTankModel` 노드 역할 분류를 로드 시 enum으로 사전 계산했다.
  - 메인·그림자 패스에 프러스텀 컬링(6평면 구 교차, 벽은 세그먼트 단위 컬링 포함)을 추가하고, 같은 `SandTankModel*` 프롭을 정렬·배치(`beginBatch`/`drawStaticInBatch`/`endBatch`, 단일 파트 프롭은 VAO/텍스처 1회 바인딩)해 `glUseProgram`·`ShadowMap::ApplyUniforms()`·상태 재설정을 최소화했다. 대시 잔상·탱크 루프도 배치 처리했다.
  - 그림자 패스에서 바닥(`FloorTile`), 차선(`LaneMarker`), 파편(`Debris*`), VFX(`ExplosionCore`/`ShockRing`), 발사체(`shells`/`ProjectileFallback`)를 제외했다.
  - `ArenaScene::buildFrame` 프레임 벡터 사전 `reserve` 및 `displayedColliders_`·`PreviewRenderer` 큐 벡터 재사용으로 프레임당 힙 재할당을 줄였다.

## 10. 공용 파일 원복, 적 상속 분리, 바닥 셰이더 수정, 카메라 비충돌 (2026-12-04)

- 공용 파일 원복: `src/shared/RenderBridge.h`(namespace shared)와 `assets/tanks/tank.fs`(재성 그림자·동적광 블록 포함)를 c8501f5 상태로 되돌렸다. 적 리컬러는 tmpBoxing 안에서 휘도 그레이스케일 사본 텍스처 × tint로, 중형 배율은 pose.bodyOBB 크기로 계산한다.
- 적 상속 분리: `src/game/Enemy.h/.cpp`의 추상 `Enemy`와 `RedTankEnemy`·`HeavyTankEnemy`·`HoverEnemy`. `ArenaScene`은 `std::unique_ptr<Enemy>`로 보관하고 `enemyView()`로 순회한다. 맵 `enemies[].type`(red/heavy/hover)으로 종류를 정하며 빌드 시 생성 헤더에도 들어간다. 호버 적은 `hover-enemy-v4.glb`로 다시 그린다.
- 바닥 미표시 원인: `assets/tmpBoxing/floor.vs` 앞에 UTF-8 BOM이 두 번 들어가 정점 셰이더 컴파일이 실패했고, 바닥이 단색 폴백 박스로 그려졌다. BOM을 하나로 고치고 셰이더 로더가 연속 BOM을 모두 건너뛰게 했다. 첫 프레임에 `[tmpBoxing] Floor diag` 로그를 남긴다.
- 모션 블러: 게임 시간이 느려지면(`timeScale() < 0.995`) `PreviewFrame::motionBlurWeight`가 0으로 빠르게 줄어 대시 잔상이 꺼진다.
- 카메라: `fitCamera`·`boundFollowEye`의 충돌 밀어내기를 없애 카메라를 물리 대상에서 뺐다(맵 범위·지면 높이만 유지). 카메라→플레이어 선분(반경 1.2 m 캡슐)에 걸린 벽·소품은 메인 패스에서 그리지 않고 그림자는 유지한다.

## 11. 블러 범위, 바닥 기준면, 깊이 기반 카메라 컬링 (2026-12-04)

- 모션 블러는 조준(트릭샷) 슬로우에서만 끄고, 대시 약슬로우에서는 유지한다.
- POM 요철이 평면 아래로 그려져 탱크가 떠 보였다. 바닥 평면을 요철 깊이 절반(0.12 m)만큼 올려 요철 중간이 지면(y=0)에 오게 했다.
- 카메라 가림 컬링을 깊이 판정으로 바꿨다. 물체 전체가 플레이어보다 0.35 m 이상 카메라 쪽에 있고 화면에서 플레이어를 덮을 때만 숨긴다. 플레이어가 올라선 점프대는 숨기지 않는다.

## 12. 포탑·차체 메시 겹침과 잔상 정리 (2026-12-04)

- 원인: `sand-tank.glb`의 포탑 하단(y=0.815)이 회전 반경 안의 차체 돌출판(최대 y=0.86)보다 낮다. 그래서 일부 포탑 각도에서 포탑 모서리가 차체를 뚫었다. 점프로 차체가 기울면 특히 잘 보였다.
- 수정: `SandTankModel::drawInBatch`가 SandTank의 포탑·포신을 포탑 위쪽 축으로 0.05 m(×모델 배율) 올려 그린다. 물리 포즈, 발사 위치, 충돌은 그대로다.
- 대시 잔상은 과거 차체 경로만 따라간다. 포탑과 포신은 현재 조준 각도를 과거 차체에 옮겨 그려서, 마우스로 포탑을 돌릴 때 위아래 사본이 겹치지 않는다.
- 잔상과 플레이어 본체는 휘도 리컬러를 쓰지 않는다(`allowRecolor=false`). 리컬러는 적에만 쓴다.

## 13. 반동 유형별 코믹 회전 비행, 반동 중 잔상·글로우 (2026-12-04)

- `ComicImpact { Hit, Fire, Blast }`를 추가하고 `applyComicLaunch(종류, 방향, 세기)`로 바꿨다. 래그돌 샌드박스 게임처럼 크게 날아가며 정해진 횟수만큼 빠르게 회전한다.
  - 타격(Hit): 포탄 진행 방향으로 17 m/s, 위로 15.5 m/s. 뒤로 2~3바퀴 구른다.
  - 발사(Fire): 지상 사격 반동. 뒤로 9.5 m/s, 위로 11 m/s. 백플립 1바퀴. 공중 사격은 기존처럼 감쇠 반동을 쓴다.
  - 폭발(Blast): 위로 17.5 m/s. 진행축 회전에 요(yaw)와 무작위 기울기를 섞어 3~4바퀴 회오리치며 돈다.
- 회전은 차체 로컬 고정축으로 정수 바퀴를 돈다. 예상 비행시간의 75% 안에 끝나므로 출발 자세로 돌아와 착지 정렬이 짧다. 회전 중에는 자유 회전 상한(`flip.maxSpin`), 감쇠, 하강 정렬을 건너뛴다. 벽타기 중에는 회전을 멈췄다가 이어서 돈다.
- `PreviewFrame::playerComicLaunch`(회전 중 1, 비행 중 0.55)가 잔상을 켠다. 잔상 색은 블룸 임계값보다 밝은 HDR 주황(2.6, 1.75, 0.85)이다. 그래서 `render::Bloom` 설정을 바꾸지 않아도 회전 궤적이 빛난다. 조준 슬로우에서는 기존처럼 잔상이 꺼진다.
- 잔상 농도: 기본은 기존의 45%로 낮췄다. 차체 가속도(평활화한 속도의 변화율)가 3~25 m/s²이면 최대 150%까지 진해진다. 빨리 올라가고(7/s) 천천히 빠진다(1.6/s). 코믹 비행 중에는 최대 농도를 쓴다.

## 14. render 미사용 기능 정리 (2026-12-04, 재성 검토 필요)

- 점검 결과: CameraController·Easing·ExternalRenderBackend·ParticleFx::Update/CollectShots 등은 호출처가 없다. TexturedModelDemo·Bloom 톤맵·그림자 토글은 디버그 키 전용이다.
- 작성되지 않은 부분에는 API 주석만 달았다. `ExternalRenderBackend.h`에는 미구현 표시와 예상 인터페이스를, `ParticleFx.h`에는 Update/CollectShots가 런타임에 호출되지 않는다는 설명을 달았다.
- 작성됐지만 쓰지 않던 기능 사용: `render::BloomSettings::strength`를 `main.cpp`에서 코믹 비행 중 기본값 +0.55까지 올리고(10/s), 끝나면 기본값으로 되돌린다(3/s). 공용 진입점 변경이므로 PR에서 재성 검토를 받는다.
- 미사용 render 기능 적용(`main.cpp`만 수정, render 소스는 그대로):
  - 줌 렌즈: `render::CameraController`를 0(와이드)~1(트릭샷) 렌즈 블렌드로 써서 FOV를 `Easing::easeOutExpo`로 좁힌다(속도 2.6/s). 카메라 위치는 기존 스프링 스플라인을 그대로 쓴다.
  - 흔들림: 렌즈 킥을 `Easing::Evaluate<Sinc>`(freq 6, decay 5) 포락선으로 바꿨다. 크게 튄 뒤 반대로 살짝 되튀고 0.6초 안에 잦아든다. 위치 흔들림은 `game::CameraShake`를 그대로 쓴다.
  - 그림자 광원: `ShadowMap::SetLightDirection(-0.5, 1, 0.7)`을 초기화 때 명시했다. 셰이더에 하드코딩된 확산광 방향과 같아야 하므로, 바꿀 때는 tank.fs와 floor.fs도 함께 바꾼다.
  - 스카이박스: 줌 중에는 `Skybox::setIntensity`로 하늘을 72%까지 어둡게 한다.
  - 동적광 영구광: 코믹 비행 중 플레이어를 따라다니는 주황 영구광(ttl 0, fadeOut 끔, 반경 7.5 m)을 `Allocate`/`Get`/`Free`로 관리한다. 라운드 재시작의 `Clear()` 뒤에는 핸들이 무효가 되어 다시 할당한다.

## 15. 라이브 에디터: 한글 깨짐, 시간·경로 스플라인, 아레나 재컴파일 (2026-12-04)

- 한글 깨짐 원인: 게임 프로젝트가 `/utf-8` 없이 컴파일돼서 `LiveLink.cpp`의 한글 리터럴이 CP949로 `live/telemetry.json`에 기록됐다.
  - 게임 쪽: `#pragma execution_character_set("utf-8")`을 넣고, 로그와 desc를 기록하기 전에 `ensureUtf8()`로 변환한다.
  - 에디터 쪽: 받은 문자열을 `repairStrings()`로 복구하고, malgun 폰트에 범위 필터를 걸지 않고 기호 폰트를 병합한다.
  - 근본 해결은 게임 vcxproj에 `/utf-8`을 추가하는 것이다. 공용 설정이라 재성과 합의 후 결정한다.
- 시간 보간 스플라인: `game::EaseSpline`(최대 16키, Catmull-Rom 또는 monotone Hermite)과 `easeOr`를 추가했다. 에디터 곡선 패널에서 점을 드래그·추가·삭제하면 `flip.align`(R 정렬)과 `flip.settle`(착지 회복)에 바로 적용된다. `TankEntity`의 두 진행률 계산이 스플라인을 우선 쓰고, 없으면 기존 smoothstep을 쓴다.
- 순찰 경로 스플라인: `enemies[].patrolSpline {enabled, closed, tension, samples}`(선택 필드)를 추가했다. 카디널 스플라인으로 샘플링한 점을 적이 따라간다. 에디터 맵 패널에서 웨이포인트 편집과 곡선 미리보기를 지원한다.
- 아레나 재컴파일: 에디터 "아레나 빌드" 패널이 다음 순서로 동작한다.
  1. 맵과 BT를 저장한다.
  2. `quit_game`으로 게임을 닫는다.
  3. vswhere로 찾은 MSBuild로 `ChaosTankArena.vcxproj`를 빌드하고 로그를 패널에 흘린다.
  4. 성공하면 게임을 다시 실행한다.
  - 명령 seq는 양쪽 모두 이전 파일 값에서 이어 쓴다. 게임은 시작 시 남아 있던 명령을 무시한다.
- 작업 분담: 에디터 구현은 서브에이전트가 했다. Claude는 검토, `TankEntity` 연결, 커밋을 맡았다.

## 16. 확산광과 그림자 광원 통일 (2026-12-04, 재성 검토 필요)

- `tank.fs`와 `floor.fs`에 하드코딩돼 있던 확산광 방향 `vec3(-0.5, 1.0, 0.7)`을 `u_ShadowLightDir`로 바꿨다. 이제 `ShadowMap::SetLightDirection` 하나로 밝은 면과 그림자가 함께 움직인다. 유니폼을 받지 못한 프로그램은 이전 상수를 쓴다.
- 이번 브랜치에서 셰이더를 건드린 이전 수정(agy의 `tank.fs` 리컬러)은 이미 되돌려져 `origin/main`과 같다. 이번 변경은 위 한 줄 교체뿐이다. 브랜치에 남은 `RenderBridge.h` 차이는 맵 소품·VFX 열거값 추가(이전 커밋들)로, 지우면 빌드가 깨지므로 그대로 둔다.
