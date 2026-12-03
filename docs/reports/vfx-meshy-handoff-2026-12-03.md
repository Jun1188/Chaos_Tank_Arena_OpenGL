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
