# 제안: 나무통 전용 폭발 이펙트 (render 담당 인계)

- 작성: 2026-12-03 변준영(game) 측.
- 담당: 이펙트 영역은 박재성(render)이 작성한다. game 측은 이벤트와 데이터만 제공한다.
- 리뷰: `src/shared/RenderBridge.h`와 `src/main.cpp`를 함께 바꾸므로 PR 리뷰 대상이다.

## 1. 현재 상태

| 위치 | 내용 |
|---|---|
| `src/game/ArenaScene.cpp` `explodeDrum` | `FXKind::Explosion`을 scale `1.8`, `sourceId = drum.id`로 한 번 발행한다. 화면 흔들림 버스트 `explosionBursts_`의 지속 시간은 `kDrumBlastSeconds = 0.36`이다. |
| `src/main.cpp` `updateFrameEffects` | `shared::FXKind::Explosion`을 `render::FxKind::Explosion`과 `DynamicLightPool::SpawnExplosion`으로 연결한다. |
| `src/render/ParticleSystem.cpp` `FxKind::Explosion` | 탱크 피격·발사 반동과 같은 프리셋(섬광 1, 불꽃 16, 스파크 20, 연기 12, 검은 파편 10)이다. 나무통만의 특징이 없다. |
| `src/tmpBoxing/PreviewRenderer` | 폭발 뒤에는 `barrel-damaged.glb`가 정적으로 남는다. |

drum 폭발의 게임 판정 값: 폭발 반경 8.5, 피해 최대 45, 연쇄 기폭 반경 5.0, 기폭 지연 0.13 s, Blast 단계 0.36 s.

## 2. 제안 인터페이스

1. `shared::FXKind`에 `DrumExplosion`을 추가한다. 값은 목록 끝에 두어 기존 값과 순서를 유지한다.
2. game 측 교체 지점: `src/game/DrumFx.h`의 `fx::appendDrumExplosionFx` 한 곳뿐이다. 본문의 `RENDER-API` 주석 줄을 살리고 `temporary composite` 블록을 지우면 된다. 호출부(`explodeDrum`)는 바꾸지 않는다. 크기 차이는 render 프리셋이 정하므로 scale은 1.0이다.
3. `src/main.cpp` 스위치: `DrumExplosion`을 `render::FxKind::DrumExplosion`으로 매핑한다. 광원은 기존 `SpawnExplosion`보다 크고 길게 둔다. 예: 반경 약 12, 지속 약 0.7 s. 근처 플레이어에게는 화면 흔들림을 준다. 예: `cameraShake.impulse(0.5f, 0.8f)`, 거리 감쇠는 선택.
4. `render::FxKind`에 `DrumExplosion`을 추가하고 `ParticleSystem::EmitBurst`에 프리셋을 둔다.

## 3. 연출 요구(게임 측 바람)

- 탱크 피격 폭발과 한눈에 구별되어야 한다. 기름통 느낌이 나게 더 크고 낮게 퍼지는 화염과 짙은 검은 연기를 원한다.
- 구성 예시(수치는 render 판단):
  - 큰 섬광 1: `sizeEnd` 약 6.
  - 버섯형 화염: 위로 솟는 불꽃 약 24개와 지면을 따라 퍼지는 불꽃 고리 약 16개.
  - 검은 기름 연기: 약 18개, 수명 약 2~3 s, 천천히 상승.
  - 나무 파편 파티클: 갈색 계열, 중력 적용, 약 14개.
  - 바닥 먼지 고리: 기존 `Dust` 재사용 가능.
- 연쇄 폭발 시 여러 통이 0.13 s 간격으로 터진다. 파티클 풀(기본 4096)과 광원 풀(16) 한도를 넘지 않는지 확인이 필요하다. 예: 한 번 폭발에 광원 1개, 파티클 약 90개 이하.

## 4. 선택 확장 — 메시 파편

- `assets/props/debris-wood.glb`가 있다(109 tris, 상자 중심 원점, 긴 변 1.0).
- 메시 파편이 필요하면 game 측이 파편 상태(위치·회전·수명)를 `PreviewFrame`에 실어 줄 수 있다. 그리기 방식(인스턴싱·그림자 포함 여부)은 render가 정한다.
- 원하면 render 측에서 데이터 형식을 지정해 달라. game 측이 맞춰 구현한다.

## 5. 적용 순서

1. render: `FxKind::DrumExplosion` 프리셋과 main 매핑 PR.
2. game: `explodeDrum` 발행 종류 교체(위 PR에 함께 포함해도 된다).
3. 확인: F11 디버그 버스트처럼 단독 재생 키를 두면 튜닝이 편하다. 필요하면 라이브 에디터의 `set_render_flag`에 연결할 수 있다.

## 6. 현재 임시 이펙트 (확인용, 2026-12-03)

- 위치: `src/game/DrumFx.h` `appendDrumExplosionFx`. `explodeDrum`은 이 함수만 호출한다.
- 구성은 기존 FX 조합이다.
  - 핵심 `Explosion` 1개: scale 2.2, 중심 +0.35 m. 광원 1개.
  - 바닥 `Landing` 1개: 먼지 고리, scale 1.8.
  - 방사형 `Impact` 5개: 스파크, 광원 없음.
- 그래서 연쇄 폭발에서도 통 하나당 광원 1개로 유지된다.
- render API가 들어오면 2번 절차대로 함수 본문만 교체한다.
