# 최종 감사·구조 보고서 (2026-12-03)

- 작성: 변준영(game) 측. Claude가 스크립트(grep·git log)로 정적 감사를 수행했다.
- 기준 브랜치: `game/cp08-editor`. main보다 12커밋 앞서 있고, 아직 푸시하지 않았다.
- 범위:
  - 폴더 소유권과 namespace 일치 여부
  - 모듈 간 include 방향
  - 브랜치별 교차 수정
  - 미구현 항목
  - 아키텍처·렌더 순서·루프 구조
- 빌드와 플레이 검증은 하지 않았다. 사용자가 맡는다.

## 1. 결론

1. **game 브랜치가 `src/render`를 수정한 기록은 없다.** 예외는 초기 설정 커밋 `ffb459f`의 `src/render/Sources.props` 1건이며, 승인된 설정 범위였다.
2. **팀 리뷰가 필요한 커밋은 3건이다.** 이번 브랜치에서 `src/main.cpp`를 바꾼 커밋이 3건(`cb42dfa`, `e818f80`, `6ff59d6`) 있다. 병합 전에 박재성의 PR 리뷰를 받아야 한다.
3. **의존 방향이 거꾸로인 곳은 render 쪽 1곳이다.** `src/render/ParticleFx`가 `game/ArenaScene.h`를 include한다(render → game). game → render include는 없다.
4. **namespace 위반은 실질적으로 2건이다.**
   - `render/Easing.h`: 최상위 `Easing` namespace다.
   - `render/ExternalRenderBackend`: namespace가 없고, 호출하는 곳도 없다.
   - 둘 다 render 소유이므로 제안만 한다.

## 2. namespace 감사

전체 52개 파일 중 45개는 일치한다. 나머지는 다음과 같다.

| 파일 | 발견 | 판정 | 제안 |
|---|---|---|---|
| `src/game/MiniJson.h` | `game` 안의 `detail` | 정상(중첩) | 없음 |
| `src/game/Physics.h` | `game` 안의 `Physics` | 정상(중첩) | 없음 |
| `src/render/Easing.h:9` | 최상위 `Easing`, `Easing::Internal` | 위반 | `render::Easing`으로 감싼다. render 담당 결정. |
| `src/render/ExternalRenderBackend.h/.cpp` | namespace 없음, 빈 클래스, 호출 없음 | 위반, 미사용 | `render::`로 옮기거나 삭제한다. render 담당 결정. |
| `src/render/ParticleFx.h:6` | `game::PreviewFrame` 전방 선언 | 의존 역전 | 아래 3절 참고 |
| `src/main.cpp` | 진입점 | 해당 없음 | 없음 |

## 3. include 방향

| 방향 | 위치 | 판정 |
|---|---|---|
| game → render | 없음 | 정상 |
| render → game | `src/render/ParticleFx.cpp:2`가 `game/ArenaScene.h`를 include한다. 주석은 읽기 전용(CameraController와 같은 방식)이라고 적혀 있다. | 경계 위반이다. 제안: 파티클 입력을 `shared/RenderBridge.h`의 FX 이벤트 목록만 받게 바꾼다. **팀 협의가 필요하다.** |
| render → tmpBoxing | `src/render/ParticleSystem.cpp:2`가 `tmpBoxing/AssetPath.h`를 include한다. 코드에 `[temp]`로 표시돼 있다. | 임시 허용. tmpBoxing을 없앨 때 render 경로 도우미로 바꾼다. |
| tmpBoxing → game, render | `PreviewRenderer.h`가 `game/ArenaScene.h`를, `PreviewRenderer.cpp`·`SandTankModel.cpp`가 `render/ShadowMap.h`를 include한다. | tmpBoxing은 원래 양쪽을 잇는 임시 통합층이라 정상이다. |

## 4. 브랜치·커밋 감사

| 브랜치 | main 대비 | 결과 |
|---|---|---|
| `game/cp01`, `cp02`, `cp03-integration`, `cp065-playfeel` | 0 (병합됨) | main 이력에 포함된다. |
| `origin/render/effects-camera` | 0 (병합됨) | main 이력에 포함된다. |
| `game/cp07-camera-flip` | 1 | `cb42dfa`가 `src/main.cpp`를 수정했다. |
| `game/cp08-editor` | 12 | 아래 표 참고 |

main 전체 이력의 작성자별 수정 영역(파일 단위 누적 횟수):

| 작성자 | game | render | shared·main.cpp | tmpBoxing |
|---|---|---|---|---|
| junyoung365 (변준영) | 117 | 1 (`ffb459f` 설정) | 25 | 23 |
| rachimel (박재성) | 0 | 23 | 1 | 3 |

`game/cp08-editor`에서 `src/game` 밖을 수정한 커밋:

| 커밋 | 파일 | 리뷰 |
|---|---|---|
| `cb42dfa` 뒤집힘 복원·카메라 궤도 | `src/main.cpp` | PR 리뷰 필요 |
| `e818f80` 라이브 에디터 연동 | `src/main.cpp` | PR 리뷰 필요 |
| `6ff59d6` 에디터 개체 관리 | `src/main.cpp` | PR 리뷰 필요. `applySceneCommand` 한 줄로 최소화했다. |
| `8a0b9a5` 선택적 모션 블러 | `src/tmpBoxing/PreviewRenderer.*` | tmpBoxing(game 측 임시층)이다. render로 옮길 때 함께 인계한다. |

`src/shared`는 이번 브랜치에서 수정하지 않았다.

## 5. 미구현·임시 항목

| 항목 | 상태 | 다음 단계 |
|---|---|---|
| 나무통 전용 폭발 | `src/game/DrumFx.h`의 임시 조합(Explosion + Landing + Impact×5). 교체 지점은 `RENDER-API` 주석 한 줄이다. | 박재성이 `FxKind::DrumExplosion`을 추가하면 함수 본문만 교체한다. `docs/proposals/drum-explosion-fx.md` 참고. |
| 모션 블러 | 전체 화면 블러는 없다. 플레이어 잔상만 있고, 직접 주행 입력 중에만 켜진다(`controlBlend_`). 위치는 tmpBoxing `PreviewRenderer`다. | render 본 구현으로 옮길 때 `PreviewFrame::playerDriveInput`을 사용한다. |
| ExternalRenderBackend | 빈 클래스, 호출 없음 | 실제 렌더 경로는 `main.cpp` → `tmpBoxing::PreviewRenderer`다. 존치 여부는 팀이 결정한다. |
| 라이브 에디터 `debug_view` | 렌더러 지원이 없어 로그만 남긴다. | render 협의 |
| 에디터 BtPanel 기본 트리 | 예전 3분기 트리다. 게임 쪽 `assets/ai/enemy_bt.json`과 다르다. | 에디터 측에서 맞춘다(후속). |
| Meshy 추가 prop 8종 | `assets/props/`에 반입만 했다. 렌더러·맵 연결은 없다. | 팀 협의 |

## 6. 아키텍처

```mermaid
flowchart LR
  ED[라이브 에디터 별도 창] <-- live/*.json --> LL[game::LiveLink]
  subgraph APP[src/main.cpp Application]
    UP[Update] --> RD[Render]
  end
  subgraph GAME[src/game 변준영]
    AS[ArenaScene] --> TE[TankEntity]
    AS --> PH[Physics OBB SAT]
    AS --> BT[EnemyBt 해석기]
    AS --> MD[MapData]
    AS --> TS[TrickshotController]
    TM[TimeManager 120Hz]
    HUD[GameHud]
  end
  SH[src/shared RenderBridge.h]
  subgraph TMP[src/tmpBoxing 임시층]
    PR[PreviewRenderer] --> STM[SandTankModel]
  end
  subgraph RENDER[src/render 박재성]
    SM[ShadowMap] ; SK[Skybox] ; BL[Bloom] ; PF[ParticleFx/System] ; DL[DynamicLightPool] ; CC[CameraController]
  end
  UP --> TM --> AS
  UP --> LL --> AS
  AS -- PreviewFrame --> PR
  AS --> SH
  PR --> SM
  RD --> SK & BL & PF & HUD
  PF -. 역의존 .-> AS
```

## 7. 프레임 루프

```mermaid
flowchart TD
  A[입력·마우스 델타] --> B[수동 카메라 갱신]
  B --> C["simDelta = dt × 에디터 배속 (일시정지·한 스텝)"]
  C --> D[TimeManager.beginFrame, dt 최대 0.25 s]
  D --> E{consumeStep?}
  E -- 예 --> F["ArenaScene.fixedUpdate 1/120 s"]
  F -->|재시작| G[입력·시간·광원·파티클 리셋]
  F --> E
  E -- 아니오 --> H[updateRealTime 실시간 연출]
  H --> I["buildFrame(alpha) → PreviewFrame"]
  I --> J[잔상 기록 · FX 이벤트 → 파티클/광원]
  J --> K[카메라 제시]
  K --> L[serviceLiveEditor: 텔레메트리·명령 처리]
  L --> M[Clear → Render]
```

## 8. 렌더 순서 (카메라 0 기준)

1. `Clear`
   - 화면 지우기
   - `Bloom.BeginFrame`: 이후 3D 그리기는 HDR FBO로 들어간다.
2. `ShadowMap.RenderDepthPass`
   - `PreviewRenderer.drawShadowCasters`
3. `Skybox.draw`
4. `PreviewRenderer.draw`
   - 맵·탱크·통·잔상
   - 에디터 와이어프레임 옵션
5. `TexturedModelDemo`: 테스트 큐브, 선택
6. `ParticleFx.Draw`
   - 불투명 객체 뒤에 그린다.
   - 깊이 쓰기를 끈다.
7. `Bloom.EndFrame`
8. `GameHud.draw`
   - `PresentedView` 기준

## 9. 팀 확인 요청

1. `src/main.cpp` 변경 3커밋 리뷰.
2. `ParticleFx`의 `game/ArenaScene.h` 의존 제거 여부와 방법.
3. `Easing`·`ExternalRenderBackend` namespace 정리 여부.
4. `FxKind::DrumExplosion` 추가 시점.
5. 추가 prop 8종의 렌더 연결 범위.
