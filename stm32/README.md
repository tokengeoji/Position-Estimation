# STM32 관제 펌웨어

한백전자 HBE-MCU-MULTI의 STM32F103RBT6용 C 프로젝트다. IAR에서 `Getting_start.eww`를 열고 `EMB_FLASH` 구성을 빌드한다. `EMB_FLASH/Exe/Getting_start.hex`가 수업의 DFU 변환에 사용할 Intel HEX 파일이다. 벡터 테이블은 `0x08003000`에 있다.

## 첫 연결과 입력

키트 UART의 기본 통신은 9600 baud, 8N1이다. 단일 센서 연속 시험은 `STREAM S1`, 종료는 `STREAM OFF`다. 리셋 후에는 명령을 기다리며, 센서 측정과 ESP32로의 위치 전송은 계속된다.

매 스캔마다 `M,seq,t_ms,count[,corridor,x_mm,y_mm...]`으로 유효 좌표를 모아 보내고, 이어서 `R,S1,S2,S3,S4,S5` 원시 거리도 전송한다. 다른 복도의 위치는 함께 보낸다. 인접한 두 센서가 같은 코너를 보고하면 한 위치로 합친다. 각 센서가 ECHO 하나를 읽으므로 한 센서 앞에 겹친 두 물체는 구분할 수 없다. ESP32 USB에서 115200 baud로 `?`를 보내면 최근 거리와 위치를 함께 볼 수 있다.

위험구역 1은 지도에서 X 39~53 cm, Y 16~23 cm다. S2가 이 구역에서 표적을 감지하면 1,024 Hz 연속음이 나고, 좌표를 잠깐 잃으면 약 1초간 유지된다. 위험구역 2는 ROOM의 S5다. S5가 2~5 cm(20~50 mm) 반사를 두 번 연속 받으면 3,000→2,200→3,000 Hz의 짧은 소리를 반복하고, 두 구역의 경보가 겹치면 S5 소리를 우선한다.

| 구역 | 피에조 기능 전환 | 활성 상태 표시 |
| --- | --- | --- |
| 1 · S2 | 0번 버튼 → PC0 | PC2 → LED0 |
| 2 · ROOM S5 | 1번 버튼 → PC1 | PC3 → LED1 |

리셋할 때 두 구역의 피에조 기능은 모두 켜진다. 버튼을 누를 때마다 해당 기능과 LED가 함께 전환된다. S5 소리는 가까운 물체가 감지된 동안만 반복하고 첫 범위 밖 측정이나 무응답, 잘못된 ECHO에서 멈춘다. S5의 지도 표시는 실제 반사에 따라 갱신되며 전원 직후 반사가 한 번도 없으면 미확인 상태다.

PC UART(9600 baud)에서 `ALARM`을 보내면 `ALARM Z1=1 Z2=1 PC0=0 PC1=0 PC2=1 PC3=1`처럼 응답한다. `Z1/Z2`는 피에조 활성 상태, `PC0/PC1`은 버튼 입력, `PC2/PC3`은 LED 출력 핀 수준이다.

1. 전원을 끈 상태에서 아래 표와 배선계획을 대조한다. 초음파 ECHO 레벨, 공통 GND, 서보용 전원 용량을 실물에서 확인한다.
2. 키트 UART USB 단자를 PC에 연결하고 9600 baud, 8N1, 흐름제어 없음으로 연다. `RAW`와 줄 끝 문자를 보내면 `R,S1_mm,S2_mm,S3_mm,S4_mm,S5_mm` 순서로 마지막 거리 추정값이 돌아온다. `-1`은 아직 측정이 없거나 Echo가 유효하지 않다는 뜻이다. 빈 복도와 표적을 놓은 상태에서 각각 반복 측정한다.
3. 기본 설정은 v6 설계 좌표를 사용한다. 5 × 5 cm 표적을 S1 앞 약 105 mm에 두면 표적 중심 좌표는 약 (400, 90) mm다. 필요하면 문을 닫고 빈 모형에서 `CAL EMPTY`를 실행한다. S5 경보는 자동으로 판정되며, 서보는 끝점 보정 전까지 `UNSET`이다.
4. `SAFE`, `CAUTION`, `DANGER`, `ARRIVED` 중 한 줄을 보내면 `OK`를 반환한다. 관제 출력 PA4/PA5는 각각 켜짐/꺼짐, 점멸/꺼짐, 동시 점멸, 둘 다 켜짐이다. 점멸은 500 ms마다 바뀐다. 알 수 없는 줄은 `ERR COMMAND`로 응답한다. 줄 끝은 CR, LF 또는 CRLF를 쓸 수 있다.
5. 운영자가 `ARRIVED`로 도착을 허가한 후 **4×3 키패드**의 숫자 0을 누르면 보정된 열림 펄스 폭을 적용한다. 문 상태는 명령한 PWM 목표를 뜻한다. 4행을 1 ms 간격으로 스캔하고 5번의 같은 판정 후 눌림을 한 번 처리한다. 문은 열린 상태를 유지한다. 리셋 시 설정된 닫힘 펄스로 시작하므로 기구와 전원의 상태를 먼저 확인한다.

| 용도 | 기본 핀과 주변장치 |
| --- | --- |
| UART1 관제 단말 | PA9 TX → 키트 TX0, PA10 RX ← 키트 RX0 |
| UART3 화면 | PB10 TX → ESP32 RX, PB11 RX ← ESP32 TX, 115200 baud, 8N1 |
| S1~S4 | TRIG PC8~PC11, ECHO PA0~PA3 / TIM2 CH1~4 |
| S5 | TRIG PC12, ECHO PB6 / TIM4 CH1 상승·CH2 하강 캡처 |
| 경보 기능 LED0/1 | PC2/PC3, HIGH일 때 점등 |
| 관제 명령 출력 | PA4/PA5 |
| 피에조 | PA6 / TIM3 CH1 |
| 문 서보 | PA8 / TIM1 CH1, 20 ms 주기, MOE 활성 |
| 4×3 키패드 | C0/C1/C2는 PB5/PB8/PB9, R0/R1/R2/R3는 PC7/PC4/PC5/PC6, 키패드 0은 PC6·PB8 |

PC0/PC1 버튼 입력은 내부 풀다운을 쓰며 눌렀을 때 HIGH다. 전원을 끄고 키패드의 C0~C2와 R0 네 선을 새 핀으로 옮긴 후 연결한다. PA4/PA5의 관제 출력과 PC2/PC3의 LED0/1 출력은 각각 별도 LED 입력에 연결한다.

## 실측 보정

- **설치와 거리**. 센서 중심이 높이 8 cm인 벽의 윗면에서 2 cm 아래라면 바닥 윗면에서 6 cm다. 설계 표적 높이도 6 cm여서 빔이 윗모서리를 스칠 수 있다. `RAW`로 확인하면서 센서 전면을 수직 반사면 가운데에 맞추거나 표적에 더 높은 평판을 댄다. 거리(mm)는 ECHO 왕복 시간(µs) × 343 / 2000을 반올림한다. 60 ms 슬롯을 사용해 S1~S4는 각각 약 480 ms마다, S5는 약 120 ms마다 측정한다.
- **경로와 표적 중심**. `site_corridors[0..3]`은 S1~S4의 위치·방향과 유효 경로를 mm로 정의한다. +x는 오른쪽, +y는 아래쪽이다. 현재는 가로·세로 50 mm인 표적이 복도 축에 정렬됐다고 가정해 반사면 거리에서 중심까지 25 mm를 더한다. 인접한 두 후보가 같은 코너에서 x·y 모두 15 mm 이내면 코너 좌표 하나로 합친다. 충돌하거나 범위를 벗어난 값은 미확인으로 전송한다.
- **빈 복도 보정**. 키트 UART에서 `CAL EMPTY`를 보내면 `CAL EMPTY START` 후 아홉 바퀴의 데이터를 수집한다. 센서별로 최소 7개가 유효하며 중앙값에서 ±10 mm 이내일 때 `OK CAL EMPTY b1,b2,b3,b4`로 S1~S4 배경 거리(mm)를 반환하고 네 값을 함께 적용한다. `ERR CAL EMPTY S번호`가 나오면 이전 값을 유지한다. 수집 중 같은 명령에 `BUSY CAL EMPTY`가 돌아온다. 보정값은 STM32 RAM에 저장되므로 리셋 후에는 설계값으로 시작한다.
- **S3 고정 반사**. 빈 복도에서 관측한 16.4 cm 벽 반사를 포함해, S3 원시 거리 15 cm 이상은 모두 지도 표적에서 제외한다. `RAW`에 측정값을 남긴다. 센서 방향과 설치를 바꿨다면 `SITE_S3_IGNORE_FROM_MM`을 빈 복도 실측에 맞춘다.
- **ROOM 센서**. 지도 표시는 왼쪽 위를 원점으로 ROOM 안쪽 X 2.5 cm, Y 4.0 cm다. 이 지점에서 도면상 문까지는 약 11 cm다. 경계 시험은 평평한 표적을 S5 정면 5 cm 근처에 두고 `RAW`의 S5 값으로 확인한다. 50 mm는 감지 범위에 포함되며, 51 mm부터 경보음이 멈춘다. TIM4가 PB6의 상승과 하강을 별도로 기록하고, 두 번 연속 가까운 반사가 확인되면 복도 좌표 주기를 기다리지 않고 화면에 ROOM 이벤트를 보낸다. PC UART의 `S5`로 ECHO 상태를 확인한다. `NO_RISE`는 상승 펄스를 받지 못한 상태, `NO_FALL`은 상승 뒤 하강을 받지 못한 상태, `PIN_HIGH`는 측정 시작 전에 ECHO가 이미 높았던 상태다.
- **서보**. 사용한 서보의 제품 자료와 무부하 측정으로 확인한 두 펄스 폭(µs)을 `SITE_SERVO_CLOSED_US`, `SITE_SERVO_OPEN_US`에 넣는다. 둘 다 0보다 크고 20 ms보다 작으며 서로 달라야 출력이 켜진다. 이 소프트웨어 검사는 실물 허용 펄스 범위나 기계적 이동 한계를 판정하지 않는다. 실측까지의 기본값은 0이다.

## 소스 대응표

| 파일 | 근거와 역할 |
| --- | --- |
| `Library/inc`, `Library/src` | 수업 예제에 포함된 STMicroelectronics MCD Application Team의 STM32F10x Firmware Library V1.0. 원본 헤더와 필요한 드라이버 구현을 보존했다. |
| `board`, `config`, `Getting_start.*`, `stm32f10x_vector.c`, `stm32f10x_it.*`, `System_func.*` | `4.INTERRUPT/2.Int_timer`의 IAR 시작 코드·링커·벡터가 기반이다. 사용 ISR, 드라이버 목록과 구성 매크로를 변경했다. PLL 기동 대기에 상한을 두고 실제 APB/HCLK에서 타이머 분주값을 계산한다. |
| `hardware.c` | 키패드 행·열은 `2.GPIO(Input)/version_2/2.Keypad/main.c`, PWM 구성은 `3.Timer_PWM_PIEZO/2.PWM`와 `3.PIEZO`에 근거한다. LED 핀 단위 출력, TIM1 서보, TIM2/4 상승·하강 캡처, 트리거 순서와 타임아웃은 배선계획 05·07·08절 및 해당 ST 드라이버의 API를 조합했다. |
| `serial.c`, `main.c` | USART 설정은 `5.UART/version_2/2.INT_UART`와 ST USART 드라이버에서 가져왔다. 비차단 UART 큐, 위치 선택, LED/경보/문 상태와 프레임 생성은 배선계획의 동작을 연결하는 응용 C 코드다. |
| `site_profile.h` | S1~S4의 v6 경로 좌표·표적 오프셋·공칭 배경 거리와 S5·서보의 독립 보정값. |

STM32F103xB의 포트 기본 매핑과 타이머 클록은 ST 데이터시트 Table 5와 clock tree를 따른다. 입력 캡처, CCxOF, PWM 출력 활성화 및 USART의 SR→DR 플래그 해제 순서는 ST 레퍼런스 매뉴얼에서 확인할 수 있다. [ST 데이터시트 DS5319](https://www.st.com/resource/en/datasheet/stm32f103rb.pdf) · [ST 레퍼런스 매뉴얼 RM0008](https://www.st.com/resource/en/reference_manual/rm0008-stm32f101xx-stm32f102xx-stm32f103xx-stm32f105xx-and-stm32f107xx-advanced-armbased-32bit-mcus-stmicroelectronics.pdf)
