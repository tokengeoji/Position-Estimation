# SAVE — 작업자 위치 추정 및 위험구역 접근 경보 시스템

SAVE는 **작업자의 이동을 모형 표적으로 재현하고, 복도 내 위치와 위험구역 접근 상태를 관제 화면에 표시하는 임베디드 시스템**이다. 초음파 센서로 측정한 거리를 모형 지도 위의 좌표로 바꾸고, 전자종이에 위치를 표시하며 LED와 피에조로 현장 상태를 알린다. 관제자는 PC에서 상태 명령을 보내고 센서 측정값을 조회할 수 있다.

STM32가 센서 측정·위치 계산·경보·입출력을 담당하고, ESP32가 UART로 받은 정보를 7.5인치 흑백 전자종이에 표시한다. 카메라나 착용 장치 없이 설치된 센서와 복도 구조를 이용하는 방식이며, 실제 작업자 대신 5 × 5 cm 표적을 사용하는 모형 프로젝트다.

## 주요 기능

| 기능 | 동작 |
| --- | --- |
| 복도별 위치 추정 | S1~S4의 거리와 미리 정한 센서 위치·방향으로 좌표를 계산한다. 서로 다른 복도에서 감지한 표적을 최대 네 개까지 전달하고, 같은 코너를 가리키는 인접 측정은 한 점으로 합친다. |
| 전자종이 관제 지도 | 유효한 위치를 받으면 자동으로 추적 화면으로 전환한다. 검은 점과 cm 좌표를 표시하고, 감지가 끊기면 현재 점을 지우고 마지막 좌표를 남긴다. |
| 위험구역 접근 경보 | S2가 담당하는 구역의 위치 조건에 따라 연속음을, 목적지실 S5가 가까운 물체를 감지하면 세 번의 짧은 소리를 반복한다. 두 구역의 경보는 버튼으로 각각 켜고 끈다. |
| 관제 상태 표시·진단 | PC의 SAFE·CAUTION·DANGER·ARRIVED 명령을 LED 상태에 반영하고, RAW·S5·ALARM 명령으로 거리와 경보 상태를 조회한다. |
| 문 제어 연동 | ARRIVED 이후 키패드 0을 새로 누르면 문을 한 번 여는 조건부 로직이 있다. 배포 설정은 서보 펄스 폭이 0으로 비활성화되어 있어, 실물 보정 전에는 작동하지 않는다. |

## 구성과 동작 원리

**초음파 센서 5개 → STM32 → UART → ESP32 → 전자종이 지도**

STM32에는 경보용 피에조, 버튼·LED, 키패드와 서보 제어 신호를 연결한다. PC 관제 명령은 STM32의 별도 UART로 받는다.

| 구성 | 사용 장치·환경 |
| --- | --- |
| 현장 제어 | 한백전자 HBE-MCU-MULTI, STM32F103RBT6, C / STM32F10x SPL / IAR |
| 거리 측정 | HC-SR04P 5개: 복도 S1~S4, 목적지실 S5 |
| 지도 표시 | Good Display ESP32-L + DESPI-C02 + Seeed T075A04, 800 × 480 흑백 |
| 현장 입출력 | 피에조, 버튼·LED, 4×3 키패드, SG90 서보용 출력 |
| 모형 설계 | 바닥 55 × 40 cm, 복도 폭 14 cm. 제작도 기준 치수이며 실측값과 구분한다. |
| 통신 | 보드 간 115200 baud / 8N1, PC 관제용 STM32 UART 9600 baud / 8N1 |

초음파 센서 하나는 전방 물체까지의 거리 하나를 읽는다. 한 축은 측정 거리로 계산하고 다른 축은 복도 중심선에 고정해 위치를 추정한다. 사람을 식별하거나 같은 복도 안의 여러 사람을 개별 추적하는 기능은 없다. S5의 목적지실 표시는 복도 위치 네 개와 별개인 장애물 감지 표시다.

센서는 S5 → S1 → S5 → S2 → S5 → S3 → S5 → S4 순서로 측정한다. 코드의 60 ms 슬롯 기준 S1~S4는 각각 약 480 ms, S5는 약 120 ms 주기다. 이는 설정으로 계산한 값이며, 전자종이의 화면 갱신 속도나 실측 지연을 뜻하지 않는다.

## 확인된 결과와 적용 범위

| 구분 | 확인 범위 |
| --- | --- |
| 실물에서 확인 | 이전 고정 지도에서 흑백 화면의 선명도와 재부팅 후 지도 유지. 최초 전체 갱신 BUSY 4,743 ms, 재부팅 후 추가 갱신 0회가 기록되어 있다. |
| 빌드·PC 시험 기록 | STM32 IAR 빌드 오류·경고 0건, ESP32 빌드 통과. 복도 좌표·코너 처리·UART 파싱·경보 조건을 모의 입력으로 확인했다. |
| 실물 재검증 필요 | 현재 지도에서 표적 이동·소실, 두 보드의 통합 통신, S5 감지·경보, 버튼·LED 및 보정 후 문 동작. S5는 과거 실물에서 NO_RISE가 기록되어 센서·배선 교차 시험이 남아 있다. |
| 위치 추정의 한계 | 정확도·누락률은 실측되지 않았다. S3는 코드상 원시 거리 150 mm 이상을 위치 계산에서 제외한다. 이 제한이 실제 모형의 감지 범위에 주는 영향은 추가 시험 대상이다. |
| 배포 ZIP | Arduino IDE용 파일 구성과 무결성은 확인한 기록이 있으나, 해당 ZIP 자체의 컴파일·실물 업로드는 재시험하지 않았다. |

흑백 드라이버 교체와 전체 화면 지우기를 함께 적용했으므로, 잔상 개선을 드라이버 교체 하나의 효과로 단정하지 않는다. 이 저장소의 빌드·모의 시험 통과는 실제 현장 안전 성능을 검증했다는 뜻이 아니다.

[실물 로그와 화면 수정 과정](docs/epaper-monochrome-fix.md) · [실험·빌드 기록](docs/프로젝트_진행현황.md) · [남은 실물 시험](TODO.md)

## 자료 안내

- **설치·실행:** 아래 실행 순서 · [그림으로 따라 하는 조립·업로드 안내](docs/처음부터_따라하기.html)
- **배선·모듈:** [핀 연결과 하드웨어 배치](docs/하드웨어_연결.md) · [모듈·UART·인터럽트 정리](docs/modules-and-technologies.md)
- **모형·화면:** [조립도·평면도·재단도](docs/foam-v6.md) · [전자종이 지도와 좌표](docs/epaper-map-v6.md)
- **실물·원본 기록:** [조립 사진·도면·보존 자료](docs/notion-archive/README.md)
- **개발 환경:** [ESP32 실행·진단 안내](esp32/README.md) · [부품·라이브러리·도구 버전](docs/esp32-eink-versions.md)

## 바로 실행하기 (STM32 + ESP32)

### 1. STM32 실행 (IAR / DfuSe)

**최종 펌웨어 그대로 사용 — IAR에서 다시 빌드할 필요 없음.**

1. [SAVE_v6_tracking.dfu 다운로드](firmware/SAVE_v6_tracking.dfu).
2. STM32 키트 USB를 PC에 연결한다. MCU Power를 끄고 PROG 버튼을 누른 채 MCU Power를 켠 뒤 PROG 버튼을 놓는다.
3. DfuSe Demonstration에서 **Choose → SAVE_v6_tracking.dfu → Upgrade → Yes**를 누른다.
4. `Upgrade successful` 확인 후 **RESET** 버튼을 누르면 실행된다.

**소스를 수정한 경우에만 다시 빌드:** 저장소 전체 압축 해제 → IAR에서 `stm32/Getting_start.eww` 열기 → `EMB_FLASH` 선택 → **Project → Rebuild All** → DFU File Manager에서 `stm32/EMB_FLASH/Exe/Getting_start.hex`를 DFU로 변환 → 위 방법으로 업로드.

### 2. ESP32 실행 (Arduino IDE, CLI 없이)

**[ESP32 전용 Arduino IDE ZIP 다운로드](esp32/SAVE_v6_ESP32_ArduinoIDE.zip)** — 최종 스케치와 흑백 E-Ink 드라이버, 라이브러리, 공통 좌표 설정 포함.

1. ZIP 전체를 압축 해제한다. `ControlRoom` 폴더와 내부 파일 구조를 유지한다.
2. Arduino IDE 2에서 최초 한 번 **File → Preferences → Additional boards manager URLs**에 다음 주소를 추가한다.

   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```

3. **Boards Manager → esp32 by Espressif Systems → 3.3.12**를 설치한다.
4. **File → Open → ControlRoom/ControlRoom.ino**를 연다.
5. **Tools → Board → esp32 → ESP32 Dev Module** 및 연결된 ESP32-L 포트를 선택한다.
6. **Verify(✓) → Upload(→)**. 업로드 후 자동 재시작한다.

Arduino CLI, PowerShell 스크립트, 별도의 ESP32epdx 라이브러리 설치는 필요 없다.

### 3. 두 보드 실행

1. 전원을 끈 상태에서 [기존 배선도](docs/하드웨어_연결.md)대로 연결한다.
2. ESP32-L에 전원을 공급하고 STM32의 RESET을 누른다.
3. 복도에 표적을 놓으면 첫 유효 좌표 수신 후 자동으로 추적 모드로 전환한다.
4. 필요할 때만 Arduino IDE Serial Monitor(115200 baud)에서 `U`(추적), `?`(상태), `C`(화면 지우기 후 다시 표시)를 사용한다.

CLI 사용 시 저장소 전체를 받은 뒤 `./esp32/build.ps1 -UploadPort COM번호`로 빌드·업로드할 수 있다. [CLI 상세 실행 방법](esp32/README.md#windows-powershell에서-arduino-cli-사용하기).

Arduino IDE ZIP에는 `f35b93605c0f`의 소스·공통 설정과 고정 제조사 드라이버를 `build.ps1 -PrepareIde` 방식으로 통합했다. ZIP 구성 이후의 컴파일·실물 업로드는 별도 확인이 필요하다.

## 빌드와 초기 설정 (상세)

다른 Windows PC에서는 프로젝트 전체를 새 폴더에 내려받아 압축을 푼 뒤 `stm32/Getting_start.eww`를 연다. 저장소의 `.gitattributes`가 STM32의 C·헤더·어셈블리·IAR 설정 파일을 Windows 개행(CRLF)으로 지정한다. 이전 소스 ZIP을 풀어 사용하던 경우 새 폴더에서 시작하고, 보정한 `site_profile.h` 값이 있으면 옮긴다. STM32는 수업용 IAR EWARM, ESP32는 Arduino IDE 2와 Espressif의 esp32 보드 패키지 3.3.12을 사용한다. [IAR 편집기 개행 설정](https://docs.iar.com/ewarm/10.1x/en/ide-project-management-and-building/the-development-environment/reference-information-on-the-ide/editor-options.html) · [Git 개행 설정](https://git-scm.com/docs/gitattributes#_eol)

| 대상 | 프로젝트 | 시작 방법 |
| --- | --- | --- |
| 한백전자 HBE-MCU-MULTI · STM32F103RBT6 | [IAR 워크스페이스](stm32/Getting_start.eww) | 실습 환경인 IAR Embedded Workbench for Arm에서 `EMB_FLASH`를 선택하고 **Project → Rebuild All**을 실행한다. |
| Good Display ESP32-L · ESP32-S 모듈 | [전자종이 프로젝트](esp32/) | Arduino IDE에서 준비된 `ControlRoom.ino`를 열고 **ESP32 Dev Module**과 실제 USB 포트를 선택한 뒤 **검증(✓)**과 **업로드(→)**를 차례로 누른다. |

STM32는 실습 예제에 동봉된 **STM32F10x Firmware Library V1.0**을 사용한다. 시작 코드, 클록, 인터럽트 벡터, 링커는 키트의 DFU 부트로더 영역을 보존한다. 새 HEX 파일은 `stm32/EMB_FLASH/Exe/Getting_start.hex`에 생성된다. 수업에서 사용하는 DFU File Manager로 HEX를 DFU로 변환하고, 보드를 PROG 모드에 넣은 뒤 DfuSe Demo에서 애플리케이션을 내려받을 수 있다.

**STM32 업로드** · DfuSe Demo에서 [위치 추적용 SAVE_v6_tracking.dfu](firmware/SAVE_v6_tracking.dfu)를 선택해 Upgrade한 뒤 PROG를 놓고 RESET을 누른다. 위치 추적판과 [예전 센서 단독 시험판](https://github.com/tokengeoji/mcu/releases/tag/piezo-check-v1)을 파일명으로 구분한다. **ESP32 업로드** · 저장소의 `esp32` 폴더에서 `.\build.ps1 -PrepareIde`를 실행한다. 출력된 `ControlRoom.ino`를 Arduino IDE에서 열고 ESP32 Dev Module과 USB-C 연결 시 나타나는 CH340 포트를 선택한다. [ESP32 업로드 순서](esp32/README.md)

**첫 위치 확인** · v6 도면대로 센서를 고정하고 5 × 5 cm 표적의 평평한 면을 S1 정면 약 105 mm에 둔다. 키트 UART(9600 8N1)에 `RAW`를 보내 첫 거리 열을 확인한다. 다른 복도가 비어 있으면 ESP32 USB(115200)의 `?`에 `POSITION S1 x_cm=40.0 y_cm=9.0`과 `current=1`이 나오고 e-ink에 검은 점이 표시된다. PA6에 키트 PIEZO를 연결하면 키패드 1~5를 누르는 동안 해당 센서의 유효 ECHO마다 확인음이 난다.

## 배선

보드의 핀 인쇄를 기준으로 연결한다. 두 제어 보드는 GND를 공유한다. STM32·ESP32 사이의 신호는 3.3 V TTL이며 보드별 전원 출력은 따로 둔다.

ESP32 단독으로 고정 지도를 확인할 수 있다. v6 입구 아래 `START`에는 검은 테두리와 검은 중심을 가진 출발점, 위험구역에는 검은 점선이 보인다. ESP32 USB에서 115200 baud로 `?`를 보내면 이 부팅의 완료 횟수와 유지 기록(`retained`)이 나온다. 첫 표시 뒤에는 `1`과 `retained=1`, 저장된 지도를 유지한 재부팅 뒤에는 `0`과 `retained=1`이 정상이다. 패널을 교체했거나 기존 그림을 덮어쓰려면 `H`를 보낸다. [배선 사진과 화면 진단](docs/처음부터_따라하기.html#blank-display) · [실물 검증 로그](docs/epaper-monochrome-fix.md)

ESP32-L은 부품 면의 USB-C 단자를 위로 둔다. 양방향 결선용 점퍼 3개는 모두 오른쪽 빨간 버튼 아래의 노란 **커넥터 P6**에 꽂는다. 위에서 첫째가 `SCL`, 둘째가 `SDA`, 셋째가 `3V3`(비움), 넷째가 `GND`다. 왼쪽의 노란 8구 **커넥터 P9**는 이번 UART 연결에서 비워 둔다. [실물 사진으로 위치 찾기](docs/esp32-connectors.png)

**위치 전송에 필요한 두 선**은 STM32 PB10 → P6 둘째(SDA), STM32 GND ↔ P6 넷째(GND)다. P6 첫째(SCL) → STM32 PB11까지 연결하면 ESP32의 `READY`·`ERROR` 응답도 받는다. P6 셋째(3V3)는 비워 두고 ESP32-L은 USB-C로 전원을 공급한다. 키트의 PC용 UART는 거리 조회와 관제 명령에 쓴다.

| 장치 | STM32F103RBT6 | 반대편 |
| --- | --- | --- |
| 하이퍼터미널 | PA9 USART1_TX / PA10 USART1_RX | 실습 키트 UART 모듈 TX0 / RX0. USB 직렬 포트를 PC에 연결 |
| 전자종이로 전송 | PB10 USART3_TX | 커넥터 P6 위에서 둘째 **SDA** (9번 핀, GPIO21 / UART2 RX) |
| 전자종이에서 수신 | PB11 USART3_RX | 커넥터 P6 위에서 첫째 **SCL** (10번 핀, GPIO22 / UART2 TX) |
| 보드 간 기준 전위 | GND | 커넥터 P6 위에서 넷째 **GND** (7번 핀) |
| 복도 센서 S1…S4 | TRIG PC8, PC9, PC10, PC11 순서 / ECHO PA0, PA1, PA2, PA3 순서 | 각 센서의 TRIG / ECHO. ECHO는 TIM2_CH1…4 |
| ROOM 센서 S5 | TRIG PC12 / ECHO PB6 | PB6의 ECHO 상승·하강을 TIM4 채널 1·2가 각각 캡처 |
| 위험구역 경보 버튼 0 / 1 | PC0 / PC1 | 눌렀을 때 HIGH. 각각 위험구역 1 / 2의 피에조 기능을 전환 |
| 위험구역 경보 LED0 / LED1 | PC2 / PC3 | HIGH일 때 점등. 각각 위험구역 1 / 2의 피에조 기능이 켜져 있으면 점등 |
| 관제 상태 표시 출력 A / B | PA4 / PA5 | 관제 명령에 따라 별도 LED를 연결할 때 사용 |
| 위험 경보와 센서 확인음 | PA6 TIM3_CH1 | 키트 PIEZO 입력 |
| 문 | PA8 TIM1_CH1 | SG90 신호선. 서보 전원은 정격에 맞는 전원 레일에서 공급하고 GND 공유 |
| 4×3 키패드 | 열 PB5 / PB8 / PB9, 행 PC7 / PC4 / PC5 / PC6 | 키패드 0은 PC6 행과 PB8 열 |

기존 키패드를 계속 쓰려면 전원을 끈 상태에서 기존 PC0~PC2에 꽂힌 C0~C2 세 선과 PC3에 꽂힌 R0 한 선을 위 표대로 옮긴다. 키트 LED0/1은 PC2/PC3에 연결하며 PA4/PA5의 관제 상태도 점등하려면 별도 LED를 연결한다.

센서 전원과 ECHO의 실제 HIGH 전압은 연결 전에 확인한다. 특히 PA0…PA3은 STM32F103RB 데이터시트에서 5 V 허용 핀으로 지정되지 않는다. 5 V ECHO가 나오는 모듈은 레벨을 변환한 뒤 연결한다. [ST 데이터시트의 핀 정의](https://www.st.com/resource/en/datasheet/stm32f103rb.pdf)

실물 구성은 **GooDisplay ESP32-L · DESPI-C02 · Seeed SKU 104990861**이다. 지급품의 상자 SKU와 제조사 자료로 확인한 패널은 **T075A04**(UC8179, 800×480 흑백)다. 어댑터 P2와 기판 P5는 `3.3V / GND / SDI / SCK / CS / D/C / RES / BUSY` 표기를 맞춰 결합한다. 작은 DESPI-C02의 P3 RESE는 **0.47 Ω**다. [ESP32-L 회로도](https://www.good-display.com/companyfile/909.html) · [Seeed 제품 사양](https://www.seeedstudio.com/7-5-Monochrome-ePaper-Display-with-800x480-Pixels-p-5788.html) · [패널 데이터시트](https://files.seeedstudio.com/wiki/Other_Display/750-epaper/7.5_inch_Monochrome_ePaper_Display_Datasheet.pdf)

## 관제 명령과 데이터

PC는 **9600 baud, 8N1, 흐름 제어 없음**으로 연결한다. 명령은 대문자 ASCII 한 줄이다. CR, LF 또는 CRLF로 끝낸다.

| 입력 | LED A | LED B | 효과 |
| --- | --- | --- | --- |
| `SAFE` | 켜짐 | 꺼짐 | 양호 |
| `CAUTION` | 점멸 | 꺼짐 | 경계 |
| `DANGER` | 점멸 | 점멸 | 위험 |
| `ARRIVED` | 켜짐 | 켜짐 | 관제자가 도착을 확인. 이후 키패드 0을 새로 누르면 보정된 서보로 문을 한 번 연다. |
| `RAW` | 유지 | 유지 | `R,S1,S2,S3,S4,S5` 순서로 측정 거리(mm)를 읽는다. 미측정·시간 초과는 -1이다. |
| `S5` | 유지 | 유지 | ROOM 센서의 거리, ECHO 수신 상태와 장애물 판정을 확인한다. |
| `ALARM` | 유지 | 유지 | 피에조 활성 상태 `Z1/Z2`와 버튼 입력·LED 출력 핀 `PC0~PC3`의 수준을 확인한다. |

관제 출력 PA4·PA5의 점멸 간격은 500 ms다. 전원을 켜면 두 구역의 피에조 기능이 켜진다. 0번 버튼은 위험구역 1, 1번 버튼은 위험구역 2를 각각 전환한다. LED0·LED1은 해당 피에조 기능이 켜진 동안 점등한다. S5가 2~5 cm(20~50 mm) 반사를 두 번 연속 받으면 장애물 점과 경보음이 시작된다. 첫 범위 밖 측정이나 무응답, 잘못된 ECHO에서 소리가 멈춘다. 피에조 설정과 무관하게 거리 측정과 지도 표시를 계속한다. 서보는 보정 후 보드 리셋 시 닫힘 위치로 돌아간다.

보드 간 UART는 **115200 baud, 8N1**이다. `M,seq,t_ms,count[,corridor,x_mm,y_mm...]`은 복도 좌표 묶음이고 `D,echo,hit_mm`은 S5의 ECHO 상태와 감지 거리다. 감지된 물체가 없으면 `hit_mm=0`이다. `R,S1,S2,S3,S4,S5`는 원시 거리, `S,command,alarm,door`는 상태다. 이전 표시 펌웨어용 단일 좌표 `P` 프레임도 보낸다. 모든 프레임은 CRLF로 끝난다. 지도 왼쪽 위가 원점이며 오른쪽이 +x, 아래가 +y다.

## 모형 보정과 실물 확인 순서

1. 수신된 `RAW` 값과 줄자로 잰 거리를 비교한다. 빈 복도의 배경 거리, 물체가 있을 때 판별 가능한 거리 차이, 다섯 센서의 공통 유효 범위를 기록한다.
2. 센서 원점과 축은 55 × 40 cm v6 제작도, 중심 보정은 50 mm 표적 기준이다. `CAL EMPTY`로 빈 복도의 S1~S4 배경 거리를 보정할 수 있다. 리셋하면 설계값으로 돌아간다. 인접한 두 센서가 같은 코너를 가리키면 한 점으로 합친다. 빈 복도 벽 반사 구간이 시작되는 S3 원시 거리 15 cm부터 지도 추적에서 제외한다. `RAW`에는 측정값이 계속 나온다.
3. S5 정면 8~10 cm에서 먼저 원시 거리를 확인한다. 표적을 5 cm 근처에 두고 `RAW`의 S5 값이 50 mm일 때 ROOM 점과 경보음이 시작되고, 51 mm가 들어오면 소리가 멈추는지 확인한다. 1번 버튼을 누를 때마다 LED1이 전환되는지 확인한다. `NO_RISE`가 계속 나오면 S5의 PC12 TRIG, PB6 ECHO, 전원과 공통 GND를 확인한다. [검증 현황](docs/프로젝트_진행현황.md)
4. 서보에 문을 연결하기 전에 허용되는 닫힘·열림 펄스 폭을 확인한다. 값을 반영해 다시 빌드한 뒤 `ARRIVED`와 새 키패드 0 입력으로 모형 문이 한 번 열리는지 확인한다.
5. 첫 위치 수신 후 전자종이에서 점이 이동하는지, 표적이 사라지거나 UART가 끊겼을 때 점이 지워지는지 확인한다. 수동 고정 화면은 `H`, 수동 추적은 `U`, 상태 조회는 `?`다.

## 구현 근거

- **실습 환경과 SPL** — `C:\mcu`의 IAR 프로젝트, `System_func.*`, `stm32f10x_vector.c`, `STM32F10x_FLASH.icf`, ST 배포 헤더·소스를 기준으로 삼았다. 라이브러리 호출은 트리에 포함한 버전으로 컴파일한다. 타이머 입력 캡처와 USART 동작은 제조사 레퍼런스에 따른다. [ST RM0008](https://www.st.com/resource/en/reference_manual/cd00171190.pdf)
- **장치별 동작** — 제공된 GPIO 입력·출력, PIEZO, 인터럽트, UART 및 모터 실습과 `2조_위험구역_관제실_흐름_배선계획.html`의 배선·추적·관제 절을 사용했다. 5개 센서의 순차 측정, 모형 좌표 추정, 관제 명령과 화면 처리는 이 과제를 위한 통합 코드다.
- **전자종이** — Good Display의 ESP32-L·DESPI-C02와 GDEY075T7 흑백 예제를 기반으로 Seeed T075A04 패널을 구동한다. [ESP32-L 개발 키트](https://kr.good-display.com/news/193.html) · [Good Display ESP32 흑백 예제](https://github.com/gooddisplayshare/ESP32epdx/tree/d5ed3b777bedb9b407ccff09dc810a9248eb7926/examples/2-Colors%20%28BW%29/7.5/GDEY075T7)

## 보관 · 서보 회전식 초음파 탐지기

주제 전환 때 작성한 초음파 스캐너는 보관 자료로 남긴다. [스캐너 코드·설명](ultrasonic-scan/) · [배선도 PDF](ultrasonic-scan/docs/wiring.pdf) · [스캐너 ZIP](ultrasonic-scan.zip). 이전 [키패드·PC 지도 스캐너](archive/keypad-scanner/README.md)에는 해당 버전의 소스, 지도 앱과 DFU 3종이 들어 있다.
