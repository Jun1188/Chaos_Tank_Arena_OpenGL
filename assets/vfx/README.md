﻿# VFX 에셋 (`assets/vfx/`)

Meshy로 생성한 폭발 VFX 메시 모음이다. 렌더 모듈(`src/render`, 박재성 담당)이 추후 직접 로드해 사용하도록 배치해 두었으며, 현재는 `tmpBoxing` 임시 렌더러(`src/tmpBoxing/PreviewRenderer.cpp`)가 `shared::BoxModelKind::ExplosionCore`·`ShockRing`으로 임시 렌더링한다.

## 파일 목록

- `explosion-fireball.glb`: 폭발 불덩이 코어 메시. 루트 노드 정규화 크기 `1.0(X) × 0.974(Y) × 0.948(Z)`(바닥 중앙 원점, 가장 긴 수평변 `1.0`). 단일 주황 텍스처.
- `shock-ring.glb`: 폭발 충격파 링 메시. 파일 원본은 XY 평면에 세워져 있으며(`1.0 × 0.8072 × 0.45`, 두께 방향 Z, 바닥 `y = 0`), 바닥에 평평하게 눕힌 뒤 크기는 `1.0(X) × 0.45(Y) × 0.807(Z)`(정확히 `0.8072`)다. 단일 주황 텍스처.

## 규격 및 원본

- **텍스처·재질**: 1K JPEG 기본색 텍스처 내장(단일 주황 재착색), 금속성(metallic) `0` · 거칠기(roughness) `0.85` 고정.
- **원본 보관**: `assets/local/meshy-vfx/`(Git 제외).
- **임시 렌더 연결**: `PreviewRenderer`는 `ExplosionCore`에 `unitCubeFromProp`, `ShockRing`에 X축 `−90°` 눕힘 변환 후 `unitCubeFromProp({1.0f, 0.45f, 0.8072f})`를 적용해 원형(XZ 1:1)으로 그린다. 렌더 모듈 인계 사항은 `docs/reports/vfx-meshy-handoff-2026-12-03.md` 참고.
