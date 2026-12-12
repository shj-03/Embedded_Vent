# STM32 PWM 제어 시스템 (`Embedded_Vent`)

> **한 줄 요약**: **Nucleo-F103RB (`STM32F103RBT6`)** 기반으로 아날로그 입력을 **1 kHz(TIM3 + ADC1 + DMA1)** 로 샘플링하여 **20 kHz PWM(`TIM1 CH1`)** 듀티를 실시간 제어하고, **USART2(115200 bps)** 모니터링 및 **IWDG** 이상 멈춤 시 자동 리셋 복구를 수행하는 임베디드 제어 시스템입니다.

---

## 1. 시연 동영상

- **YouTube 링크**: `[YouTube 업로드 후 링크 기입]`
- **공개 방식**: `일부 공개 (Unlisted)` *(전체 공개 시 `공개 (Public)`으로 수정)*

---

## 2. 시스템 스펙 및 사용 주변장치

### 2.1 기본 환경
- **타깃 보드 / MCU**: `Nucleo-F103RB` (`STM32F103RBT6`, 64-pin)
- **시스템 클럭**: `SYSCLK = 72 MHz` (`HSE Bypass 8 MHz × PLL 9`), `APB2 = 72 MHz`, `APB1 = 36 MHz`, `ADCCLK = 12 MHz`
- **시뮬레이션**: `Proteus 8.17` (`STM32F103C8`, 48-pin 모델)
- **실보드 계측**: `Analog Discovery 2` (`WaveForms`)

### 2.2 주변장치 구성 (필수 3종 + 후보 3종 = 총 6종)

| 구분 | 주변장치 | 사용 핀 (Nucleo 헤더) | 핵심 설정 및 역할 |
| :---: | :--- | :--- | :--- |
| **필수 1** | **ADC1** | `PA0` (`A0`) | 12-bit, `TIM3_TRGO` 외부 트리거 **1 kHz** 샘플링, `55.5 cycles` |
| **필수 2** | **PWM (`TIM1 CH1`)** | `PA8` (`D7`) | `PSC = 0`, `ARR = 3599` → **20.0 kHz** (분해능 약 11.8-bit), `OC1 Preload` 및 **`BDTR.MOE`** 활성화 |
| **필수 3** | **UART (`USART2`)** | `PA2`(TX), `PA3`(RX) | ST-LINK VCP, **115200 bps, 8N1**, `printf` 상태 출력 및 RX 인터럽트 명령 수신 |
| **후보 1** | **DMA (`DMA1 Ch1`)** | 내부 | `ADC1 → Memory`, `Circular`, `Half-Word(16-bit)`, `MemInc`, 2샘플 버퍼(HT/TC 콜백) |
| **후보 2** | **IWDG** | 내부 | `LSI (~40 kHz)`, `PSC = 32`, `Reload = 1249` → **약 1.0 s** 타임아웃, `RCC_FLAG_IWDGRST` 리셋 원인 판별 |
| **후보 3** | **GPIO / EXTI** | `PA5`(`D13`/LD2), `PC13`(`B1`) | `PA5` 이중 모드(PWM 듀티 비례 LED 밝기 ↔ 1 kHz 샘플링 토글), `B1` 버튼 모드 전환 |
| *(보조)* | **TIM3** | 내부 | `PSC = 71`, `ARR = 999`, `TRGO = Update` → **1 kHz (1 ms)** 하드웨어 ADC 트리거 생성 |

---

## 3. 동작 요약 및 데이터 흐름

```mermaid
flowchart LR
    IN["아날로그 입력<br/>가변저항 / AD2 W1 (0~3.3V)"] -->|"PA0"| ADC["ADC1 IN0<br/>(12-bit)"]
    TIM3["TIM3<br/>1 kHz Update TRGO"] -->|"하드웨어 트리거"| ADC
    ADC -->|"CPU 개입 없음"| DMA["DMA1 Ch1<br/>Circular Buffer (길이 2)"]
    DMA -->|"1 ms마다 HT/TC 콜백"| AVG["16샘플 이동평균 필터"]
    AVG -->|"CCR1 = 0~3600"| PWM["TIM1 CH1 PWM<br/>PA8 (20 kHz, 0~100%)"]
    AVG -->|"기본 모드"| GPIO["GPIO PA5 (LD2)<br/>LED 밝기 ↔ 1 kHz 토글"]
    BTN["PC13 (B1 버튼) / UART 'm'"] -->|"모드 전환"| GPIO
    LOOP["메인 루프 (50 ms)"] -->|"500 ms 주기"| UART["USART2 (115200 8N1)<br/>상태 출력 및 's'/'m' 수신"]
    LOOP -->|"정상 시 Refresh<br/>'s' 입력 시 ~1초 후 리셋"| IWDG["IWDG (~1.0 s)<br/>이상 멈춤 시 자동 리셋"]
```

1. **1 kHz 정주기 샘플링 및 DMA 전송**: `TIM3`가 1 ms마다 Update `TRGO`를 발생시키면 `ADC1`(`PA0`)이 변환을 수행하고, `DMA1 Channel 1`이 순환 버퍼(`adc_dma_buf[2]`)로 결과를 자동 전송합니다.
2. **이동평균 필터 및 20 kHz PWM 제어**: 매 샘플 완료 콜백(`HalfCplt` / `ConvCplt`)에서 최근 16샘플 이동평균을 계산해 노이즈를 줄인 뒤, `TIM1 CH1`(`PA8`)의 `CCR1`(`0 ~ 3600`)에 즉시 반영하여 20 kHz PWM 듀티(`0 ~ 100%`)와 내장 LED(`LD2`) 밝기를 실시간 제어합니다.
3. **1 kHz 샘플링 주기 측정 모드**: 보드 `B1`(`PC13`) 버튼을 누르거나 UART로 `'m'`을 입력하면 `PA5`(`D13`) 핀이 매 샘플 완료(1 ms)마다 토글되어 에지 간격 `1.0 ms`(`500 Hz` 구형파)로 샘플링 주기를 계측할 수 있습니다.
4. **UART 모니터링 및 IWDG 자동 리셋 복구**: 메인 루프는 `50 ms`마다 `HAL_IWDG_Refresh()`를 호출하고 `500 ms`마다 누적 샘플 수(`cnt`), ADC 전압(`mV`), PWM 듀티(`%`)를 출력합니다. UART로 `'s'`를 입력하면 고의 무한루프(hang)에 진입하여 워치독 갱신이 중단되며, 타임아웃 후 자동 리셋되고 재부팅 시 `RCC_FLAG_IWDGRST`를 확인해 복구 메시지를 출력합니다.

### UART 출력 예시 (`115200 bps, 8N1`)
```text
[Embedded_Vent] Boot OK
[IWDG] Normal boot.
[INFO] Commands: 's'=IWDG Hang Test, 'm' or B1=Toggle PA5 Mode
[STAT] cnt=510 | ADC=2048 (1650 mV) | PWM= 50% (CCR1=1800)
[STAT] cnt=1024 | ADC=3030 (2441 mV) | PWM= 74% (CCR1=2664)
[IWDG] Simulating system hang... Expect reset in ~1.0 s

[Embedded_Vent] Boot OK
[IWDG] Watchdog reset detected! System recovered.
```

---

## 4. 핵심 계산 및 검증 결과 요약

| 항목 | 설계 계산식 및 설정값 | 계산값 | Proteus 8.17 (`F103C8`) | 실보드 (`F103RB` + AD2) |
| :--- | :--- | :---: | :---: | :---: |
| **ADC 샘플링** | `72 MHz / ((71+1) × (999+1))` (`TIM3`) | `1.000 kHz` (`1.0 ms`) | `PA5` 에지 간격 `1.0 ms` (`500 Hz`) | `cnt` 0.5 s당 약 `500` 증가 (`~1 kHz`) |
| **PWM 주파수** | `72 MHz / ((0+1) × (3599+1))` (`TIM1`, `MOE=1`) | `20.0 kHz` (`50.0 μs`) | `20.0 kHz` (`50 μs` 주기, 듀티 추종) | `20.0 kHz` (`50 μs` 주기, `5~96%` 추종) |
| **UART 보율** | `36 MHz / (16 × 19.5625)` (`BRR = 0x0139`) | `115200 bps` (8N1) | Virtual Terminal 정상 출력 | ST-LINK VCP 실시간 출력 |
| **IWDG 리셋** | `32 × (1249+1) / 40 kHz` (`PR=32, RLR=1249`) | `~1.00 s` | 약 `2.2 s` 후 리셋·복구 확인* | 약 `1.0 s` 후 리셋·복구 확인 |

> \* **시뮬레이션 참고**: Proteus 8.17에는 `STM32F103RB` 모델이 없어 48핀 `STM32F103C8`을 사용하였으며, 모든 사용 핀(`PA0`, `PA2`, `PA3`, `PA5`, `PA8`, `PC13`)을 두 칩의 공통 핀으로 배치해 동일한 펌웨어(`.elf`)로 구동하였습니다. IWDG의 경우 실보드에서는 계산값(`1.00 s`)과 일치하는 약 1초 내외로 리셋되었고, Proteus에서는 VSM 시뮬레이터의 LSI/IWDG 모델링 특성상 시뮬레이션 시간 기준 약 2.1~2.3초 후 정상 리셋·복구되었습니다.

---

## 5. 알려진 한계 및 확장성

- 외부 MOSFET 구동 회로·DC 팬 및 환경 센서를 물리적으로 연결하지 않고, 입력은 가변저항 및 AD2 파형 발생기(`0.15 ~ 3.15 V`)로, 출력은 AD2 오실로스코프 파형과 내장 LED(`LD2`) 밝기로 대체 검증하였습니다.
- `PA8`에서 가청주파수 밖의 20 kHz PWM(`0 ~ 100%`)이 출력되고 있으므로, `PA0`에 아날로그 환경 센서를, `PA8`에 저측 N-MOSFET 팬 구동 회로를 연결하면 펌웨어 수정 없이 실제 환기팬 제어 시스템으로 확장할 수 있습니다.

---

## 6. 저장소 구성 및 빌드 방법

### 주요 파일
- `Embedded_Vent.ioc`: STM32CubeMX 설정 파일 (사용자 코드는 모두 `USER CODE BEGIN ~ END` 내부 작성)
- `Core/Src/`, `Core/Inc/`: 애플리케이션 및 주변장치 초기화 코드 (`main.c`, `adc.c`, `dma.c`, `tim.c`, `usart.c`, `iwdg.c`, `gpio.c`)
- `New Project.pdsprj`: Proteus 8.17 시뮬레이션 회로 파일 (`OSC Frequency = 8MHz`, `Clock Scale = Off`, `Virtual Terminal = 115200`)
- `platformio.ini`: VS Code PlatformIO 빌드·업로드 설정 (`-gdwarf-4` 적용)

### 빌드 및 업로드
- **STM32CubeIDE**: 프로젝트 Import 후 `Build` 및 `Run` (ST-LINK)
- **VS Code + PlatformIO**:
  ```powershell
  pio run
  pio run -t upload
  pio device monitor -b 115200
  ```
