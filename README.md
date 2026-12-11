# ADD'S Bling 2

Premiere Pro 얼굴 보정 이펙트 + 패널. 한 화면에서 **룩 고르기 → 클립 전체 분석 → 렌더링**.

## 구성

| 폴더 | 내용 |
|---|---|
| `core/` | 보정 엔진 (C++, Adobe 의존 없음). 얼굴 인식 · 피부 영역 · 보정 · 분석 저장 |
| `plugin/` | Premiere/After Effects 이펙트 (엔진을 감싸는 부분) |
| `panel/` | UXP 패널 |
| `models/` | AI 모델 3개 (ONNX) |
| `installer/mac/` | 원클릭 설치 `.pkg` 만들기 |
| `tools/` | 테스트 도구 (`bling_cli`: 사진에 보정 적용, `cache_test`) |

## 속도 설계

- 얼굴 분석은 **2단계에서 클립당 한 번**만 하고 저장 (`~/Library/Application Support/ADDS/Bling2/cache`).
  재생·렌더는 저장된 결과만 읽음 → AI 모델을 다시 돌리지 않음.
- 보정 계산은 얼굴 주변만, 큰 얼굴은 축소 해상도에서 계산 후 보정량만 키워서 원본 피부결 유지.
- 글로우/미스트는 1/4 해상도에서 계산.
- 측정(리눅스 4코어 CPU, 4K 프레임): 보정 약 200ms, 분석 약 80ms. Mac에서 다시 측정 필요.
- 다음: Metal GPU 보정 경로, CoreML(Neural Engine)로 분석 (`-DBLING_USE_COREML=ON`).

## Mac에서 빌드

1. 준비
   - Xcode Command Line Tools: `xcode-select --install`
   - CMake: `brew install cmake`
   - After Effects SDK (무료, Adobe 계정 필요): Adobe Developer 사이트에서 받아 압축 해제
   - ONNX Runtime 1.23.2 macOS 버전: GitHub `microsoft/onnxruntime` 릴리스의 `onnxruntime-osx-arm64-1.23.2.tgz`
2. 빌드
   ```bash
   cmake -S . -B build -DORT_ROOT=/경로/onnxruntime-osx-arm64-1.23.2 -DAE_SDK=/경로/AfterEffectsSDK -DBLING_USE_COREML=ON
   cmake --build build -j
   ```
3. 사진으로 먼저 확인
   ```bash
   ./build/bling_cli models 사진.png 결과.jpg 1 100 '#C98282' 60
   ```
4. 설치 파일 만들기
   ```bash
   installer/mac/build_pkg.sh build/plugin/BlingEffect.plugin
   ```
   생성된 `ADDS-Bling-2-2.0.0.pkg`를 더블클릭. 서명 전이라 막히면 시스템 설정 → 개인정보 보호 및 보안 → "그래도 열기".
5. Premiere 재시작 → 창 → UXP 플러그인 → ADD'S Bling

## Mac에서 처음 확인할 것 (아직 실제 Premiere에서 검증 안 됨)

1. 이펙트 패널에 `ADD'S` → `ADD'S Bling 2`가 보이는지
2. 패널에서 룩 카드 → 효과가 추가되고 프로그램 모니터에 보정이 보이는지
3. 2단계 분석: 진행률이 오르는지, 끝난 뒤 `~/Library/Application Support/ADDS/Bling2/cache`에 파일이 생기는지
4. 3단계 렌더: 진행률 이벤트가 오는지(안 오면 "렌더 중"으로만 표시), 결과가 클립 위 트랙에 올라가는지, **오디오 트랙을 덮지 않는지**
5. 렌더 프리셋: 하단 "렌더 설정"에서 `.epr` 지정 (Premiere 내보내기 창에서 ProRes 422 프리셋 저장 후 선택)

## 테스트 (리눅스/맥 공통)

```bash
cmake -S . -B build -DORT_ROOT=/경로/onnxruntime
cmake --build build -j && ./build/cache_test
```
