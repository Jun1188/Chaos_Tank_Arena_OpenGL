# Chaos Live Editor

게임과 별도 창으로 실행하는 ImGui 에디터다. 둘은 `live/` 폴더의 JSON 파일로만 통신한다. 규약은 [LIVE_PROTOCOL.md](LIVE_PROTOCOL.md)를 따른다.

## 실행

1. Visual Studio에서 저장소 루트의 `ChaosTankTools.slnx`를 연다. 게임(`ChaosTankArena`)과 에디터(`ChaosTankEditor`)가 함께 들어 있다. 기존 `ChaosTankArena.slnx`는 그대로 쓸 수 있다.
2. 솔루션 속성 → **시작 프로젝트 → 여러 시작 프로젝트**에서 두 프로젝트를 모두 **시작**으로 둔다. 두 프로젝트 모두 작업 디렉터리는 저장소 루트다.
3. `Debug | x64` 또는 `Release | x64`로 빌드하고 F5를 누른다. 게임 창과 `Chaos Live Editor` 창이 따로 뜬다. 실행 파일은 `build/x64/<구성>/ChaosLiveEditor.exe`다.
4. 에디터 상단이 `Connected`(녹색)이면 연결된 것이다. 게임이 0.25초마다 `live/telemetry.json`을 쓴다.

## 패널

| 패널 | 기능 | 게임 쪽 지원 |
|---|---|---|
| 성능 | FPS·평균·p95·최대 프레임 ms, 물리 틱, 히스토리 그래프, 경고 기준 편집 및 최근 경고 | 지원. 패스별 GPU ms는 렌더 측 계측 연결 후 표시 |
| 렌더 디버그 | 와이어프레임·그림자·블룸·파티클 켜기/끄기, 디버그 뷰 선택 | 켜기/끄기 지원. depth·overdraw·normals·shadowmap 뷰는 렌더러 셰이더 필요(팀 검토) |
| 수치 조정 | 게임이 공개한 24개 변수(카메라·뒤집힘·운동·시간) 슬라이더, 기본값 복원 | 지원 |
| 보간 곡선 | 곡선 종류·지속시간·계수 편집, 진행률과 변화율 그래프. **스플라인**: 제어점 드래그·더블클릭 추가·우클릭 삭제, Catmull-Rom/단조 선택, 기본 곡선과 겹쳐 비교 | 지속시간·계수 지원. 스플라인은 `flip.align`·`flip.settle`만 전송·텔레메트리 반영. 실제 차체 동작에 쓰려면 `TankEntity.cpp`의 `smoothProgress(u)` 두 곳을 `easeOr(...)`로 바꾸는 연결이 필요(아래) |
| 개체 | 플레이어·적·나무통·바리케이드 목록, 위치·HP·자세 상태·AI 모드, 선택·이동·생성·제거 | 지원. 선택은 게임 화면에 자홍색 표식으로 표시. 생성은 적·나무통, 제거는 적·나무통만 |
| BT | `assets/ai/enemy_bt.json` 트리 편집·저장, 실행 중 노드 강조 | 지원. 저장 시 `reload_bt`로 즉시 반영, 잘못된 파일이면 직전 트리 유지 |
| 맵 | `assets/maps/arena.json` 평면도 편집·저장. 모든 적의 순찰 경로 표시, 선택한 적의 웨이포인트 드래그·Ctrl+클릭 추가·삭제, 경로별 스플라인(장력·닫힌 루프·샘플 수) | 지원. 저장 시 `reload_map`으로 검증 후 라운드를 재시작해 반영, 검증 실패 시 기존 맵 유지(로그에 사유). 스플라인 경로는 `patrolSpline`으로 저장 |
| 아레나 빌드 | 상단 메뉴·패널의 **아레나 재컴파일**: 맵·BT 저장 → `quit_game` → 게임 종료 대기 → MSBuild(백그라운드, 로그 실시간 표시) → 성공 시 `build/x64/<구성>/ChaosTankArena.exe` 재실행(작업 디렉터리 = 저장소 루트). 실패 시 오류만 보기, 재실행 안 함 | 게임 쪽 `quit_game` 지원 필요(이번 변경에 포함). MSBuild는 `vswhere.exe`로 찾는다 |

## 성능 경고 로그

성능 모니터의 **경고 기준**에서 이번 실행에 적용할 기준을 바꿀 수 있다. 기본값은 FPS 45 미만이 1.0초 이상 지속, 프레임 p95 25ms 초과, 최대 프레임 50ms 초과, 프레임당 물리 틱 4회 초과, 텔레메트리 미갱신 또는 미수신 1.5초 이상이다. 에디터는 수신한 샘플로만 성능을 판단한다. 최대 프레임 시간은 게임이 최근 240프레임에서 집계한 값이며, 물리 틱은 게임이 마지막 프레임에서 보고한 값이다.

저장소 루트의 `log/perf-warnings-YYYY-MM-DD.log`에 로컬 시간, 지표, 비교 기준, 지속 시간과 당시 텔레메트리 요약을 추가한다. 각 경고는 시작할 때 한 줄, 해제될 때 구간의 최악값과 지속 시간을 한 줄로 기록한다. 연결이 끊기면 진행 중인 성능 경고는 측정 중단으로 기록한다. **최근 경고**에는 이번 에디터 실행에서 발생한 경고가 표시된다.

## 시간 보간 스플라인 연결 (TankEntity 담당자 작업)

게임은 스플라인을 `liveTuning().flip.alignEase` / `settleEase`에 저장하고 텔레메트리로 돌려준다. 차체 정렬·착지 복원에 실제로 쓰려면 `src/game/TankEntity.cpp`에서 다음 두 줄만 바꾸면 된다(스플라인이 없으면 기존 `smoothProgress`와 같다).

```cpp
// hull alignment (R)
const float weight = easeOr(liveTuning().flip.alignEase, u, smoothProgress(u));
// landing recovery
glm::slerp(recoilStartRot_, targetRot, easeOr(liveTuning().flip.settleEase, u, smoothProgress(u)))
```

## 사용자 확인

1. 두 창이 뜨고 에디터가 `Connected`가 되는지 본다.
2. 수치 조정에서 `camera.radius`를 바꾸면 게임 카메라 거리가 즉시 바뀌는지 본다.
3. 일시정지·한 틱·시간 배율 0.25를 눌러 게임 시뮬레이션만 멈추거나 느려지는지 본다.
4. 렌더 디버그에서 와이어프레임·블룸·그림자·파티클을 끄고 FPS 변화를 성능 패널에서 비교한다.
5. 게임을 끄면 에디터가 1.5초 안에 `Disconnected`로 바뀌는지 본다.
6. 수치 조정 패널의 설명(desc)과 상단 로그의 한글이 깨지지 않는지 본다.
7. 곡선 편집기에서 `flip.settle`을 고르고 스플라인을 켜 점을 움직인 뒤, 다음 텔레메트리에서 점이 유지되는지(되돌아가지 않는지) 본다.
8. 맵 패널에서 적을 선택하고 스플라인 곡선을 켠 뒤 저장하면, 적이 곡선을 따라 순찰하는지 본다(`reload_map`).
9. 아레나 빌드 패널에서 재컴파일을 누르면 게임이 닫히고 빌드 로그가 흐른 뒤 게임이 다시 뜨는지, 일부러 `arena.json`을 틀리게 하면 오류만 표시되고 재실행되지 않는지 본다.
