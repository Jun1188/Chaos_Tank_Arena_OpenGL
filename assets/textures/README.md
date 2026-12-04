# 아레나 텍스처 (`assets/textures/`)

## 사막 모래 바닥 텍스처

- **파일**:
  - `floor-sand-albedo.jpg` (1024×1024, sRGB 알베도)
  - `floor-sand-height.jpg` (1024×1024, 그레이스케일 높이맵 — 밝을수록 높음)
- **출처**: Meshy text-to-image 생성 사막 모래 이미지 및 동일 이미지의 그레이스케일 변환본.
- **용도**: 임시 렌더러(`src/tmpBoxing/PreviewRenderer`) 전용 바닥 평면 셰이더(`assets/tmpBoxing/floor.vs`·`floor.fs`)에서 알베도·Parallax Occlusion Mapping(POM)·높이 기울기 노멀 계산에 사용한다. `GL_REPEAT`, 밉맵(`GL_LINEAR_MIPMAP_LINEAR`), 이방성 필터링(최대 8×, 확장 지원 시)으로 샘플링한다.
- **타일 크기 및 반복 특성**:
  - 기본 월드 타일 크기: `kFloorTexWorldSize = 6.0` m (`UV = WorldPos.xz / kFloorTexWorldSize`, `assets/tmpBoxing/floor.fs`).
  - 좌우·상하 가장자리는 이음매 없이(seamless) 이어지지만, 1024² 원본 이미지 내부가 2×2 패턴으로 반복되어 있어(실효 주기 약 3 m) `floor.fs`에서 회전·저주파 밉맵(LOD 4) 명암 변조(`kFloorMacroScale = 0.23`, `kFloorMacroStrength = 0.16`)로 매크로 반복감을 완화한다.
