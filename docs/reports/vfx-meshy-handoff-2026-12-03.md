# VFX Meshy 교체 요청 (게임 → 렌더 인계, 2026-12-03)

작성: 변준영. 대상: 박재성(`src/render`, namespace `render`). VFX는 렌더 담당 영역이라 게임 쪽은 코드를 바꾸지 않았다.

## 현재 기본 도형으로 남은 VFX
| 위치 | 내용 | 비고 |
| --- | --- | --- |
| `ArenaScene::buildFrame` `explosionBursts_` | 폭발 코어를 색 큐브(`PreviewBoxItem`, Box)로 표시 | 게임이 만드는 시각 표시. 렌더가 대체 메시를 정하면 게임은 `BoxModelKind`만 바꿔 넘긴다. |
| `render::ParticleFx` (`FxKind::Explosion/Dust/Smoke/MuzzleFlash/ImpactSpark`) | 빌보드 파티클 | 렌더 소유 |
| 지면 원(`appendGroundCircle`) | 폭발 충격파 링을 선으로 표시 | 데칼 메시로 교체 가능 |

## 제안
- Meshy로 폭발 코어(저폴리 불꽃 덩어리, 발광 텍스처), 충격파 링 데칼, 파편 연기 덩어리를 생성해 `assets/vfx/`에 둔다.
- 게임 쪽 연결이 필요하면 `shared::BoxModelKind`에 `ExplosionCore`, `ShockRing`을 추가하는 방식으로 맞춘다(공용 헤더 변경이므로 PR 검토).
- 게임은 이벤트(`shared::FXEvent`)와 위치·스케일만 넘기고, 메시 선택·셰이더·블렌딩은 렌더가 정한다.

## 이번 브랜치에서 게임 쪽이 이미 바꾼 것
- 벽·바리케이드·경사로·차선·파편·바닥 타일·중형 호버 적을 Meshy 모델로 교체(`assets/props/README.md`).

## 준비된 VFX 에셋 (`assets/vfx/`)
| 파일 | 크기 (X × Y × Z) | 텍스처·재질 | 임시 렌더 연결 |
| --- | --- | --- | --- |
| `assets/vfx/explosion-fireball.glb` | `1.0 × 0.9739 × 0.9484` (바닥 중앙 원점) | 단일 주황 1K JPEG, 금속 `0` · 거칠기 `0.85` | `BoxModelKind::ExplosionCore` |
| `assets/vfx/shock-ring.glb` | 원본 `1.0 × 0.8072 × 0.45` (XY 평면 기립) → 눕힌 뒤 `1.0 × 0.45 × 0.8072` | 단일 주황 1K JPEG, 금속 `0` · 거칠기 `0.85` | `BoxModelKind::ShockRing` |

- **색 통일**: 게임의 폭발 버스트 색(`1.0, 0.50, 0.12`)과 두 VFX 메시의 텍스처를 모두 단일 주황 톤으로 통일했다. 원본은 `assets/local/meshy-vfx/`(Git 제외)에 보관하며, 요약은 `assets/vfx/README.md`에 정리했다.
- 현재는 `src/tmpBoxing/PreviewRenderer.cpp`가 두 메시를 임시 로드해 그리고 있으며, `src/render`는 건드리지 않았다.

## `render` 모듈 로드 시 참고사항
- **원점 규약**: 두 파일 모두 루트 노드에서 가장 긴 수평변을 `1.0`으로 정규화했고, 바닥 `y = 0` · XZ 중심인 **바닥 중앙 원점**을 따른다.
- **충격파 링 눕힘 변환**: `shock-ring.glb`는 파일 내에서 XY 평면에 세워져 있으므로(두께 방향 Z), 바닥(XZ 평면)에 평평하게 배치하려면 고리 중심 `(0, 0.4036, 0)` 기준으로 X축 `−90°`(또는 `+90°`) 회전한 뒤 바닥이 `y = 0`이 되도록 `+0.225`만큼 Y 평행이동한다.
  - 행렬 순서(열 벡터 기준): `T(0, +0.225, 0) * R_x(-90°) * T(0, -0.4036, 0)`
- **원형 비율 보정**: 눕힌 뒤 크기가 `1.0(X) × 0.45(Y) × 0.8072(Z)`이므로 Z를 그대로 스케일하면 타원으로 보일 수 있다. `dims = (1.0, 0.45, 0.8072)`로 나누어 단위 큐브로 정규화하거나 Z축에 `1 / 0.8072` 보정을 적용하면 XZ가 1:1 원형으로 맞는다.
