# 프로젝트 기록과 원본 자료

Notion에 있던 사진·도면·첨부 파일과 원문 기록을 보존한 자료다. 실행 방법은 [프로젝트 README](../../README.md), 현재 핀 연결은 [하드웨어 연결](../하드웨어_연결.md)을 따른다. 아래의 옛 ZIP·안내문·사진에는 당시 설정과 미검증 내용이 포함되어 있다. 원본 안내문의 상대 경로와 옛 브랜치 링크는 당시 기준이므로 현재 실행에는 위 README와 배선 문서를 사용한다.

## 보존한 기록

- 흑백 드라이버 교체와 전체 화면 지우기를 함께 적용했으며, 잔상 개선에 대한 각각의 효과는 분리 측정하지 않았다.
- S3 원시 거리 150 mm 이상은 현재 위치 계산에서 제외된다. 164 mm보다 먼 실제 표적의 감지 범위에 대해서는 최종 메모에 이의가 남아 있어 실물 재시험이 필요하다.
- 당시 소스 ZIP의 99개 파일 중 97개는 정리 전 기준 커밋 `2bbc5b3`과 개행 정규화 후 같았고, 나머지 2개는 README 문서다. 소스·DFU 누락은 없었다.

## 사진과 도면

사진은 조립·패널 시험 과정의 기록이다. 사진만으로 최신 통합 기능의 성공을 판단하지 않는다.

![조립·패널 시험 기록 19447.jpg](assets/photos/19447.jpg)

![조립·패널 시험 기록 19446.jpg](assets/photos/19446.jpg)

![조립·패널 시험 기록 19445.jpg](assets/photos/19445.jpg)

![조립·패널 시험 기록 19444.jpg](assets/photos/19444.jpg)

![조립·패널 시험 기록 19442.jpg](assets/photos/19442.jpg)

![조립·패널 시험 기록 19443.jpg](assets/photos/19443.jpg)

![조립·패널 시험 기록 19441.jpg](assets/photos/19441.jpg)

## 첨부 파일 대조표

동일한 첨부는 기존 파일을 가리키며, 고유 첨부는 원본 바이트로 보관했다. [SHA-256 대조표](manifest.json)로 28개 전부를 확인할 수 있다.

| 원본 페이지 | 파일 | 보존 위치 |
| --- | --- | --- |
| project | MCU_SAVE_v6_Final_GitHub.zip | [원본 열기](assets/project/MCU_SAVE_v6_Final_GitHub.zip) |
| project | epaper-map-v6.html | [원본 열기](assets/project/epaper-map-v6.html) |
| project | 프로젝트_진행현황.md | [원본 열기](assets/project/프로젝트_진행현황.md) |
| project | 2조_위험구역_관제실_흐름_배선계획.html | [원본 열기](assets/project/2조_위험구역_관제실_흐름_배선계획.html) |
| project | 처음부터_따라하기.html | [원본 열기](assets/project/처음부터_따라하기.html) |
| photos | 19447.jpg | [원본 열기](assets/photos/19447.jpg) |
| photos | 19446.jpg | [원본 열기](assets/photos/19446.jpg) |
| photos | 19445.jpg | [원본 열기](assets/photos/19445.jpg) |
| photos | 19444.jpg | [원본 열기](assets/photos/19444.jpg) |
| photos | 19442.jpg | [원본 열기](assets/photos/19442.jpg) |
| photos | 19443.jpg | [원본 열기](assets/photos/19443.jpg) |
| photos | 19441.jpg | [원본 열기](assets/photos/19441.jpg) |
| photos | image.png | [원본 열기](assets/photos/image.png) |
| hardware | architecture.png | [원본 열기](assets/hardware/architecture.png) |
| hardware | ultrasonic-wiring.png | [원본 열기](../ultrasonic-wiring.png) |
| hardware | breadboard-wiring.png | [원본 열기](../breadboard-wiring.png) |
| hardware | esp32-connectors.png | [원본 열기](../esp32-connectors.png) |
| hardware | field-modules.png | [원본 열기](../field-modules.png) |
| hardware | display-wiring.png | [원본 열기](../display-wiring.png) |
| hardware | foam-v6.html | [원본 열기](../foam-v6.html) |
| hardware | foam-v6-assembly.png | [원본 열기](assets/hardware/foam-v6-assembly.png) |
| hardware | foam-v6-plan.png | [원본 열기](assets/hardware/foam-v6-plan.png) |
| hardware | foam-v6-cut.png | [원본 열기](assets/hardware/foam-v6-cut.png) |
| hardware | foam-v6-detail.png | [원본 열기](assets/hardware/foam-v6-detail.png) |
| hardware | 전자종이_전원점퍼_위치.png | [원본 열기](assets/hardware/전자종이_전원점퍼_위치.png) |
| hardware | 전자종이_P1_위치.png | [원본 열기](assets/hardware/전자종이_P1_위치.png) |
| scanner | 초음파_스캐너_코드와_배선도.zip | [원본 열기](../../ultrasonic-scan.zip) |
| scanner | 초음파_스캐너_배선도.pdf | [원본 열기](../../ultrasonic-scan/docs/wiring.pdf) |

## 원문 기록

수집 시점의 원문을 그대로 보관한 텍스트다. 파일 안의 Notion 참조와 과거 브랜치 주소는 출처 기록이며 실행 안내가 아니다. 첨부의 실제 저장 위치는 위 대조표를 사용한다.

- [project 원문](original-pages/project.txt)
- [photos 원문](original-pages/photos.txt)
- [hardware 원문](original-pages/hardware.txt)
- [scanner 원문](original-pages/scanner.txt)
