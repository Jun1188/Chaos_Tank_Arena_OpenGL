# Chaos Tank Arena 코드베이스 개요 (graphify 분석 + 시각화)

기준: `game/cp10-combat-loop` 브랜치, 2026-12-05. 커밋 90개, 추적 파일 208개. 이 문서는 graphify 지식 그래프와 직접 읽은 소스·dev-log·커밋 이력을 합쳐 작성했다. 원본 그래프는 `graphify-out/`(Git 제외)에 있다.

## 1. 한눈에 보기

| 영역 | 경로 | 줄 수 | 담당 | 역할 |
| --- | --- | ---: | --- | --- |
| 게임 로직 | `src/game/` (31파일) | 9,457 | 변준영 | 고정 틱, 물리·충돌, 탱크·적 AI(BT), 트릭샷, HUD, 사운드, 맵 로더, 라이브 에디터 연동 |
| 임시 박싱 렌더러 | `src/tmpBoxing/` (6파일) | 2,587 | 변준영 | 모델·바닥·소품·2패스 반투명·잔상 블러 그리기, 경로 해석 |
| 진입점 | `src/main.cpp` | 1,134 | 공동(주로 변준영) | GLFW 루프, 공용 프레임·효과 소비, 카메라 연출, 소리·파티클 연결 |
| 공용 계약 | `src/shared/RenderBridge.h` | 207 | 공동 | `RenderFrameSnapshot`·`FXEvent`·`PresentedView`·`OBB` 등 순수 값 타입 |
| 렌더 라이브러리 | `src/render/` (31파일) | 3,902 | 박재성 | 블룸, 그림자 맵, 스카이박스, 파티클, 동적 점광원, 데칼, 비네팅, 텍스처 모델 |
| 라이브 에디터 | `tools/editor/src/` (15파일) | 4,847 | 변준영 | ImGui 별도 창: 성능·수치·곡선·개체·BT·맵·빌드 패널 |
| 맵 도구 | `tools/*.ps1`, `tools/map-editor.html` | 807 | 변준영 | 던전 절차 생성, 맵 JSON→C++ 헤더 베이크, 웹 맵 에디터 |

graphify 결과(`src` + `tools/editor/src`, 86개 파일): 노드 2,772 · 엣지 5,261 · 커뮤니티 165. 엣지의 88%는 AST로 확정(EXTRACTED), 12%는 추정(INFERRED, 평균 신뢰도 0.85)이다. 관계 종류는 references 1,146 · defines 1,144 · calls 975 · contains 756 · imports 555 · method 533 · case_of 148 · inherits 4.

차수가 높은 노드(핵심 허브): `ArenaScene`(125), `TankEntity`(112), `PreviewRenderer`(100), `RuntimeState`(96, `main.cpp`), `TrickshotController`(58), `InputBuffer`(47), `RenderFrameSnapshot`(47), `Bloom`(44). 게임 상태가 `ArenaScene` 한 곳에 모이고, 화면으로 나가는 모든 값이 `RenderFrameSnapshot`을 지나는 구조가 그래프에 그대로 드러난다.

## 2. 모듈 구조와 의존 방향

`#include` 분석 결과 `game → shared`, `render → shared`, `main → game·render·tmpBoxing`만 있고 `game ↔ render`는 서로 내부 헤더를 직접 포함하지 않는다. 둘은 `shared/RenderBridge.h`의 값 타입으로만 만난다(`tmpBoxing`이 두 쪽을 읽는 어댑터).

```mermaid
flowchart TB
    main["src/main.cpp<br/>GLFW 루프 조립 · 효과 소비 · 카메라 연출"]
    subgraph G["src/game (namespace game) — 변준영"]
        AS[ArenaScene]
        TE[TankEntity]
        PH[Physics]
        TS[TrickshotController]
        EN[Enemy / EnemyBt]
        TM[TimeManager]
        HUD[GameHud]
        SB[SoundBank]
        LL[LiveLink]
        MD[MapData / MiniJson]
    end
    subgraph S["src/shared"]
        RB["RenderBridge.h<br/>RenderFrameSnapshot · FXEvent · PresentedView"]
    end
    subgraph R["src/render (namespace render) — 박재성"]
        BL[Bloom]
        SM[ShadowMap]
        SK[Skybox]
        PS[ParticleSystem / ParticleFx]
        DL[DynamicLightPool]
        SC[ScorchDecals]
        VG[ScreenVignette]
        TX[TexturedModel / PropModels]
    end
    subgraph T["src/tmpBoxing — 변준영"]
        PR[PreviewRenderer]
        ST[SandTankModel]
    end
    ED["tools/editor<br/>ChaosLiveEditor.exe (ImGui)"]
    main --> AS
    main --> RB
    main --> BL & SM & SK & PS & DL & SC & VG
    main --> PR & HUD & SB
    AS --> TE & PH & TS & EN & TM & MD
    AS -- buildFrame --> RB
    RB --> PR
    PR --> ST
    PR --> TX
    LL <-. "live/*.json" .-> ED
    main --> LL
```

## 3. 프레임 루프와 렌더링 파이프라인

### 3.1 한 프레임의 흐름

`Application::Update`가 게임 시간을 진행하고 `Application::Clear`·`Render`가 화면을 만든다. 시뮬레이션은 `1/120 s` 고정 틱으로만 진행하고 화면은 직전·현재 틱 사이를 `alpha`로 보간한다. 프레임당 틱은 최대 6회(게임 시간 50 ms)로 제한해 적체를 버린다.

```mermaid
sequenceDiagram
    participant U as 입력(GLFW 콜백)
    participant T as TimeManager
    participant A as ArenaScene
    participant M as main.cpp
    participant P as PreviewRenderer
    participant R as render:: (Shadow/Sky/Particle/Bloom…)
    participant H as GameHud
    U->>T: 키·마우스 → InputBuffer
    loop 고정 틱 (1/120 s, 최대 6회)
        T->>A: fixedUpdate(dt, TickCommand, PresentedView)
        Note over A: 조준 레이 · 물리/충돌(OBB) · 적 BT · 탄·폭발 · 트릭샷
    end
    A->>M: buildFrame(alpha) → RenderFrameSnapshot + FXEvent
    M->>R: FXEvent → 파티클·동적광·소리, 카메라 FOV·흔들림
    M->>M: presentArenaCamera (스플라인·프레이밍)
    M->>R: Bloom.BeginFrame (HDR FBO)
    M->>R: ShadowMap.RenderDepthPass (플레이어 추종 72 m)
    M->>R: Skybox.draw
    M->>P: draw(snapshot) — 바닥 POM · 탱크 · 소품 · 반투명 2패스
    M->>R: ScorchDecals → ParticleFx.Draw (깊이쓰기 OFF)
    M->>R: Bloom.EndFrame (추출→블러→톤맵 합성)
    M->>R: ScreenVignette.Draw
    M->>H: draw (직교 2D HUD)
```

### 3.2 렌더 패스 순서 (데이터 관점)

```mermaid
flowchart LR
    SNAP["RenderFrameSnapshot<br/>(탱크 부위 행렬 · 소품 · 탄 · FX)"] --> SHD
    subgraph FRAME["GPU 프레임"]
        SHD["① 그림자 패스<br/>2048² 깊이맵<br/>바닥·파편·VFX 제외"] --> HDR
        HDR["② HDR FBO 씬<br/>Skybox → 바닥(POM) → 탱크/소품(배치 드로우)<br/>→ 줌 차폐 반투명(α=0.14) → 그을음 데칼"] --> PAR
        PAR["③ 파티클<br/>빌보드 인스턴싱 4096<br/>Alpha → Additive"] --> BLM
        BLM["④ 블룸<br/>밝기 추출 → 블러 → 톤맵"] --> VIG
        VIG["⑤ 비네팅"] --> HUD2
        HUD2["⑥ 직교 HUD"]
    end
    HUD2 --> SCR[("화면")]
```

### 3.3 이 프로젝트에서 직접 만든 렌더 관련 부분

| 항목 | 위치 | 내용 |
| --- | --- | --- |
| 바닥 패럴랙스 오클루전 매핑 | `assets/tmpBoxing/floor.vs·fs`, `PreviewRenderer` | 알베도 + 높이 텍스처, 시야각 가변 8~32 레이어 POM, 이방성 필터, 그림자 좌표 보정 |
| 2패스 반투명 줌 차폐 | `PreviewRenderer`, `SandTankModel`, `tank.fs` | 카메라·표적 사이 가림 파츠만 α=0.14로 2패스 그림, 깊이 판정으로 점프대는 제외 |
| 가속 비례 모션 블러 곡선 | `PreviewRenderer::motionBlurCurve` | 가속 0→0.12, 0.3→0.30, 0.65→0.95, 1→1.70 (Catmull-Rom 접선 Hermite) |
| 성능 최적화 | `PreviewRenderer`, `SandTankModel`, `GameHud` | 바닥 408 드로우콜 → 1, 유니폼 위치 캐싱, 프러스텀 컬링, 동종 프롭 배치 드로우, 선 묶음 그리기 |
| 카메라 | `main.cpp`, `CameraMotion.h` | 스프링 스플라인 추적, `keepSubjectInFrame`, 쿼터니언 합성, 렌즈 FOV 이징 |
| 연기·먼지 연출 | `main.cpp` (`emitSmogTrails`, `emitDeathSmog`), `AmbientDust.h` | 재성의 절차 스프라이트 파티클을 띠 형태로 겹쳐 그림, 월드 시간에 따라 떨어지는 먼지 320개 |

박재성 담당 렌더 라이브러리(`src/render`)는 블룸·그림자 맵·스카이박스·빌보드 파티클·동적 점광원·텍스처 모델·그을음 데칼·비네팅을 제공하고, 위 연출은 이 API를 `main.cpp`에서 조합한다.

## 4. 게임 시스템 구조

### 4.1 판 흐름과 트릭샷

```mermaid
stateDiagram-v2
    [*] --> Title
    Title --> Playing: Enter
    Playing --> Victory: 깃발 3.5 m 안 도달 / 적 전멸
    Playing --> Defeat: 플레이어 파괴
    Victory --> Playing: Enter (재도전)
    Defeat --> Playing: Enter (재도전)
    Playing --> Paused: P
    Paused --> Playing: P
    state Playing {
        [*] --> Normal
        Normal --> Zoom: RMB 홀드 (슬로우 0.32→0.18배, FOV 34°→22°)
        Zoom --> Normal: RMB 해제
        Zoom --> MegaShot: LMB (메가탄, 피해 70 · 반경 11 m)
        MegaShot --> Normal
    }
```

### 4.2 적 AI (행동 트리, `assets/ai/enemy_bt.json`)

```mermaid
flowchart TD
    A{공중 또는<br/>피격 복구 중?} -- 예 --> REC[Recovery<br/>사격 정지]
    A -- 아니오 --> B{탄착 가능한<br/>드럼통 근처 플레이어?}
    B -- 예 --> HAZ[HazardShot<br/>드럼통 유폭]
    B -- 아니오 --> C{시야 안?<br/>90° · 30 m · 벽 가림 없음}
    C -- 예 --> RNG[RangedCombat<br/>스트레이프 + 사격]
    C -- 아니오 --> D{마지막 감지 위치 있음?}
    D -- 예 --> CH[Chase]
    D -- 아니오 --> PT[Patrol<br/>순찰점 / 카디널 스플라인]
```

적은 `Enemy`를 상속한 `RedTankEnemy`·`HeavyTankEnemy`·`HoverEnemy`로 나뉘고 맵 JSON의 `enemies[].type`으로 생성한다. BT는 JSON 해석기(`EnemyBt.cpp`)로 돌고 에디터에서 저장하면 `reload_bt`로 즉시 갱신된다.

### 4.3 코믹 물리와 전투 요소

- 접촉 물리: 15축 SAT(`Physics::contactOBB`), 접점 레버암 충격량(`applyImpulseAt`), AABB 사전 필터, 선분-OBB 슬랩 판정(`traceSegment`).
- 반동 3종(`ComicImpact`): Hit(포탄 17 m/s·위 15.5), Fire(지상 사격 백플립, 현재는 포신 슬라이드만), Blast(폭발 3~4회전). `BlastDash`는 Shift+Space 폭발 대시 회전 점프.
- 대시: Shift 부스트, 유지 시 최대 약 51 m/s 충전 가속, 충전 중 충돌 시 폭발과 함께 상대를 날림.
- 탄: 일반탄, 유도 미사일(최고 32 m/s), 트릭샷 메가탄(공중 발사 시 60% 꺾임 + 3.2 rad/s 유도).
- 드럼통: 1회 폭발·연쇄 유폭, 파편 3종, 폭발 반경 내 모든 전차에 `applyComicLaunch(Blast)`.

## 5. 도구(tools) 구조

### 5.1 라이브 에디터

게임과 에디터는 별도 프로세스이고 `live/` 폴더의 JSON 파일로만 통신한다(프로토콜 v1, `docs/editor/LIVE_PROTOCOL.md`). 게임이 `param_defs`로 조정 가능한 변수 목록을 공개하면 에디터가 슬라이더를 자동 생성한다.

```mermaid
flowchart LR
    subgraph GAME["ChaosTankArena.exe"]
        LL["LiveLink.cpp<br/>0.25 s 주기"]
        SC2["ArenaScene<br/>reload_map / reload_bt"]
    end
    subgraph EDT["ChaosLiveEditor.exe (ImGui)"]
        P1[성능 패널<br/>FPS·p95·경고 로그]
        P2[수치 조정<br/>24개 변수]
        P3[보간 곡선<br/>Catmull-Rom / Monotone]
        P4[개체 · BT · 맵]
        P5[아레나 빌드<br/>quit_game → MSBuild → 재실행]
    end
    LL -- "live/telemetry.json" --> EDT
    EDT -- "live/tuning.json · commands.json" --> LL
    LL --> SC2
    P4 -.->|"assets/maps/arena.json<br/>assets/ai/enemy_bt.json"| SC2
```

| 패널 | 파일 | 기능 |
| --- | --- | --- |
| 성능 | `PerfPanel.cpp`, `PerfWarnings.cpp` | FPS·평균·p95·최대 프레임, 물리 틱, 기준 초과 시 `log/perf-warnings-YYYY-MM-DD.log` 기록 |
| 렌더 디버그 | `RenderDebugPanel.cpp` | 와이어프레임·그림자·블룸·파티클 토글 |
| 수치 조정 | `ParamsPanel.cpp` | 카메라·뒤집힘·운동·시간 변수 슬라이더, 기본값 복원 |
| 보간 곡선 | `CurvesPanel.cpp` | 곡선 종류·지속시간, 스플라인 제어점 편집(최대 16점), `game::EaseSpline`과 같은 구현 |
| 개체 | `EntitiesPanel.cpp` | 플레이어·적·나무통 선택·이동·생성·제거 |
| BT | `BtPanel.cpp` | 트리 편집·저장·실행 노드 강조 |
| 맵 | `MapPanel.cpp` | 평면도 편집, 순찰 웨이포인트·스플라인, 저장 시 `reload_map` |
| 아레나 빌드 | `BuildPanel.cpp` | 저장 → 게임 종료 → vswhere로 찾은 MSBuild 실행 → 성공 시 재실행 |

### 5.2 맵 파이프라인

```mermaid
flowchart LR
    GEN["tools/Generate-DungeonMap.ps1<br/>seed 4817 · 12개 방 · 복도 12 m"] --> JSON[("assets/maps/arena.json")]
    WEB["tools/map-editor.html<br/>웹 맵 에디터"] --> JSON
    LIVE["라이브 에디터 맵 패널"] --> JSON
    JSON --> BAKE["tools/Generate-ArenaMap.ps1<br/>빌드 전 단계"]
    BAKE --> HDR["ArenaMap.generated.h<br/>(폴백 · goal 베이크)"]
    JSON --> RT["MapData::loadMapFile<br/>런타임 로드 (MiniJson)"]
    RT --> SCN["ArenaScene<br/>벽 · 경사로 · 드럼통 · 적 · 깃발"]
```

기본 맵은 240 × 300 m 던전(방 12개, 벽 접합부 96곳 모두 2.5 m 겹침으로 틈 제거, 적 18대, 경사로 12개, 폭발통 22개)이다.

## 6. 개발 이력 요약 (커밋 기준)

```mermaid
timeline
    title 커밋 흐름 (90개)
    11/07~11/14 : 저장소 생성 · 제안서
    11/25 : 프레임워크 경로 · 협업 규칙 (#1)
    11/27~11/28 : CP01 지상 사격 · CP02 트릭샷 · 코믹 물리 · 카메라
    11/29 : CP03 공용 프레임 연결 · CP04 접촉 물리 · CP05 적 BT · CP06 HUD (#2) / 재성 렌더 8커밋
    11/30 : OBB 양방향 반발 · 타이틀~승패 루프 · 카메라 스플라인
    12/03 : 라이브 에디터 · 맵 런타임화 · BT 해석기 · 코믹 넉백 · 벽타기 (#3)
    12/04 : 바닥 POM · 성능 · 카메라 컬링 · 재성 렌더 병합 · 에디터 스플라인
    12/05 : 던전 맵 · 깃발 승리 · 메가탄 · 폭발 대시 · 사운드 · 프레임 드랍 1~4단계
```

커밋 작성자별: 변준영 계정(`junyoung365` 70 + 웹 병합 6) 76개, 박재성(`rachimel`) 14개. 박재성 커밋은 11/29(스카이박스·카메라 컨트롤러·HDR 블룸·그림자 맵·파티클·동적 광원·다중 텍스처 모델·기능 연결)와 12/04(스프라이트 파티클, 나무통 FX, Meshy prop 연결, 점프 블러·비네팅·파편·그을음 데칼, 병합)에 집중된다.

## 7. 알려진 구조적 특징·주의점

- `src/tmpBoxing`은 이름과 달리 현재 실제 렌더 경로(바닥 POM, 반투명, 잔상, 배치 드로우)를 담당한다. 정식 렌더 담당 영역으로 옮길지는 팀 합의 사항이다.
- `render::CameraController`, `ExternalRenderBackend`, `ParticleFx::Update/CollectShots`는 호출처가 없거나 미구현이라 주석으로 표시했다(`docs/junDevLog-2026-12-03.md` §14).
- 공용 헤더·셰이더(`RenderBridge.h`, `tank.fs`) 변경은 박재성 검토 대상이다.
- 이 분석은 정적 분석이다. 빌드·실행 성능은 직접 측정하지 않았다.
