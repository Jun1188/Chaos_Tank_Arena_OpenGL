# Chaos Tank Arena 개발 로그 — 2026-11-29 (통합 재개 및 CP03~CP07 대비)

- **작성일**: 2026-11-29
- **담당**: 변준영 (`src/game/`, `namespace game` · 공동 연결부 `src/shared/`, `src/main.cpp` · 임시 프리뷰 `src/tmpBoxing/`)
- **기준 브랜치 흐름**: `main@ac93ed0` → `render/effects-camera@853318f` (`--ff-only` 8커밋 승계) → `game/cp03-integration` (PR #2)

---

## 1. 중단 지점 확인 및 단계별 커밋 내역

Codex 세션 중단 시점에 `dcd5e4e`(CP03 원격 푸시 및 PR #2 생성)와 `f5fd4e5`(CP04 1차 로컬 커밋, 미푸시)까지 완료되어 있었음을 확인하고, 누락 항목 보강부터 CP05·CP06·CP07 대비 패키징 폴백까지 단계별 커밋으로 이어받아 완성했다.

| 단계 | 커밋 SHA | 커밋 제목 및 핵심 내용 |
| --- | --- | --- |
| **CP03** | `dcd5e4e` | **통합: CP03 공용 프레임과 단발 효과를 게임 루프에 연결** — `src/shared/RenderBridge.h` 공용 스냅샷·`FXEvent`·`PresentedView` 분리, `main.cpp`에서 프레임당 1회 효과 소비 및 `CameraController` FOV 보간 일원화 (`src/render/` 무수정) |
| **CP04 (1차)** | `f5fd4e5` | **게임: CP04 접촉 물리와 연쇄 드럼통·탄착 보조 구현** — 15축 SAT(`Physics::contactOBB`), 접점 레버암 충격(`Physics::applyImpulseAt`), 포신 주퇴복좌, 공중 `Shift` 기동·뱅크, 드럼통 1회 폭발·연쇄 유폭, 가시 적 소프트 에임 및 포구 탄착 링 |
| **CP04 (보강)** | `9063305` | **게임: CP04 착지 충격·사선 강조와 물리 단위 검사 보강** — 측면 사격 롤 반동 대비 강화, 고고도 착지 충격파(`Landing Slam`) 주변 소품·적 흔들림, 포구 첫 충돌점 기준 조준선 길이·색상(`canHitEnemy`) 통일, `F2`에 `QA-15`·`QA-17` 단위 검사 연결 |
| **CP05** | `d0c27da` | **게임: CP05 다중 적 행동 트리와 교전 승패 구현** — 적 2대 독립 `EntityId`·HP 스폰(`spawnEnemy`), 4순위 행동 트리(`tickBrain`: 복구 → 드럼통 유폭 → 원거리 교전 → 마지막 감지 위치 추적·순찰), 적 탄환 플레이어 피격 처리, 전멸 승리·패배·`Shift+R` 재시작 연결, `F2`에 `QA-19` 단위 검사 추가 |
| **CP06** | `3ee7894` | **게임: CP06 호버 적·소품 모델 정합과 직교 HUD 구현** — Meshy 신규 에셋 4종(`hover-enemy-v4.glb`, `barrel-intact.glb`, `barrel-damaged.glb`, `projectile-prop.glb`) 반입 및 피벗·OBB·내장 텍스처·그림자/줌 차폐 반투명 패스 연결, `bloom.EndFrame()` 뒤 렌더링되는 OpenGL 2D 직교 `GameHud` 추가 |
| **CP07 대비** | *(본 커밋)* | **문서: CP07 기본 셰이더 폴백과 통합 개발 로그 정리** — `framework/local` 미설치 외부 PC에서도 동작하도록 `assets/shaders/basics/` 3종 폴백과 실행 파일 기준 리소스 탐색(`GetModuleFileNameW`, 한글 경로 대응) 연결 및 본 개발 로그 기록 |

---

## 2. 신규 반입 에셋 규격 및 모듈 경계 점검

### 2.1 반입 에셋 (`assets/`)
- `assets/enemies/hover-enemy-v4.glb`: `HoverEnemy` 루트(`Body`, `Cockpit`, `Intake_L/R`, `Sensor`, `Barrel[0, -0.596, +0.62]`) 및 `Sensor_Slit` 내장 PNG 텍스처 포함. `makeHoverEnemySpec()`에서 `-Z` 전방 기준 Y축 `180°` 보정과 호버 부양 높이(`+1.00m`)를 맞췄다.
- `assets/props/barrel-intact.glb`, `assets/props/barrel-damaged.glb`: 폭발 전 온전한 나무통과 폭발 후 바닥 잔해 모델로 분리 표시(잔해는 물리 충돌체에서 제외).
- `assets/props/projectile-prop.glb`: 발사체 속도 벡터 방향으로 탄두(`+Y` → `-Z`)를 정렬해 표시.
- `assets/shaders/basics/projectionView.vs`, `uniformColor.fs`, `transparentColor.fs`: `framework/local` 기본 셰이더 부재 시 자동 폴백용 사본(프레임워크 `Shader` 로더 규격에 맞춰 BOM 없이 저장).

### 2.2 협업 규칙 및 인코딩 점검
- **박재성 담당 영역(`src/render/*`)**: 수정 파일 `0`개. 기존 `CameraController`, `ParticleFx`, `DynamicLightPool`, `ShadowMap`, `Skybox`, `Bloom` API를 `src/main.cpp`에서 그대로 재사용했다.
- **`src/game/*`**: `namespace game`만 사용하며 `render`·`tmpBoxing` 내부 헤더 참조 없음.
- **인코딩**: 팀 공유 C++/문서/`tank.*` 파일 UTF-8 BOM + CRLF 및 `git diff --check` 공백 이상 없음 확인.

---

## 3. 사용자 빌드·실행 확인 항목 (실행 후 `GAMEPLAY_CHECKPOINTS.xlsx` 및 PR #2 기입)

1. **`Debug | x64` (`F5`) — CP03·04·05·06 통합 확인**
   - `F2` 입력 시 콘솔에서 `QA-02`, `QA-03`, `QA-06`, `QA-09`, `QA-15`, `QA-17`, `QA-19` 모두 `PASS` 출력 확인
   - 창 크기·DPI 변경 후 적 우클릭 피킹·줌(`0.32x`), 좌클릭 `1.2초` 차징 줌·해제 발사, `B` 폭발 도약(`0.55x`), `r` 차체 정렬, `Shift+R` 재시작 동작 확인
   - 줌 중 플레이어 포신과 줌 표적은 불투명하고 앞쪽 차폐물(차체·바리케이드·드럼통)만 반투명(`0.14`)인지 확인
   - 호버 적 2대의 독립 이동·사격·피격 복구(체공 중 사격 정지)·드럼통 1회 연쇄 폭발·바리케이드 앞 첫 탄착 마커 및 직격 가능 시 주황색 강조 확인
   - 전멸 시 `VICTORY`, 플레이어 체력 0 시 `DEFEAT` 배너가 블룸 번짐 없이 표시되고 `Shift+R`로 초기 상태가 완전 복구되는지 확인
2. **`Release | x64` — CP07 외부 경로 패키징 확인**
   - `build/x64/Release/`의 `ChaosTankArena.exe`, `glew32.dll`, `assimp-vc145-mt.dll`과 저장소 `assets/` 폴더만 별도 한글 경로 폴더에 복사해 실행(`framework/local` 없는 상태)
   - 두 판 연속 플레이(`Shift+R` 재시작 포함) 후 탄환·포커스·슬로우·FX 잔류 없이 `ESC`로 정상 종료되는지 확인

---

## 4. `main` 병합 및 11/29 실플레이 피드백 기반 후속 계획 갱신

- `509c342`(물리 토크·`96m` 아레나·호버 부양 `+2.25m`·`r`/`T` 조작 조정) 반영 후 `main@d5c36da`로 PR #2 병합 완료.
- 실플레이 피드백(코믹 반발·포신 반동 추가 강화, `Easing.h` 기반 점프 착지 이질감 완화, 조작감·마우스 상하 포신·`Space`/`Shift+Space` 키 매핑 개편, 폭발 모션 뼈대, 아레나 맵 디자인 및 진입–종료 플레이루프 완성)을 [GAMEPLAY_IMPLEMENTATION_PLAN.md](GAMEPLAY_IMPLEMENTATION_PLAN.md#cp065)의 **`CP06.5`** 절로 갱신 반영했다.
