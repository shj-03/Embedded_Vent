/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "dma.h"
#include "iwdg.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define ADC_DMA_BUF_LEN    2U
#define ADC_AVG_WINDOW     16U
#define PWM_PERIOD_COUNTS  3600U  /* TIM1 ARR(3599) + 1 -> 72MHz / 3600 = 20kHz */
#define LED_PWM_PERIOD_MS  16U    /* 1kHz / 16 = 62.5Hz 소프트웨어 PWM (LD2 밝기 제어) */
#define STAT_PRINT_MS      500U   /* UART 상태 출력 주기 (ms) */
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
static uint16_t adc_dma_buf[ADC_DMA_BUF_LEN];
static uint16_t adc_ring[ADC_AVG_WINDOW];
static uint32_t adc_ring_sum = 0;
static uint8_t  adc_ring_idx = 0;
static uint8_t  led_pwm_tick = 0;
static uint32_t last_btn_tick = 0;

volatile uint16_t adc_raw_latest = 0;
volatile uint16_t adc_avg_val = 0;
volatile uint32_t adc_sample_cnt = 0;
volatile uint8_t  pa5_sampling_toggle_mode = 0; /* 0: LD2 PWM 밝기 모드, 1: 1kHz 샘플링 토글 측정 모드 */
volatile uint8_t  pa5_mode_toggle_req = 0;
static uint8_t    uart_rx_byte = 0;
volatile uint8_t  iwdg_hang_request = 0;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
int __io_putchar(int ch)
{
  HAL_UART_Transmit(&huart2, (uint8_t *)&ch, 1, HAL_MAX_DELAY);
  return ch;
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_IWDG_Init();
  MX_TIM3_Init();
  MX_USART2_UART_Init();
  MX_TIM1_Init();
  /* USER CODE BEGIN 2 */
  uint8_t is_iwdg_reset = (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != RESET) ? 1U : 0U;
  __HAL_RCC_CLEAR_RESET_FLAGS();

  printf("\r\n[Embedded_Vent] Boot OK\r\n");
  if (is_iwdg_reset != 0U)
  {
    printf("[IWDG] Watchdog reset detected! System recovered.\r\n");
  }
  else
  {
    printf("[IWDG] Normal boot.\r\n");
  }
  printf("[INFO] Commands: 's'=IWDG Hang Test, 'm' or B1=Toggle PA5 Mode\r\n");

  /* USART2 1바이트 수신 인터럽트 시작 ('h': 워치독 테스트, 'm': PA5 모드 전환) */
  (void)HAL_UART_Receive_IT(&huart2, &uart_rx_byte, 1U);

  /* ADC1 보정 (실보드 오차 보정, 시뮬레이터 호환을 위해 반환값 무시) */
  (void)HAL_ADCEx_Calibration_Start(&hadc1);

  /* TIM1 CH1(PA8 / D7) 20 kHz PWM 시작 (OC1 Preload 활성화, BDTR.MOE 자동 활성화) */
  __HAL_TIM_ENABLE_OCxPRELOAD(&htim1, TIM_CHANNEL_1);
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, 0U);
  if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }

  /* ADC1 + DMA1 Ch1 순환 버퍼 시작 (TIM3 TRGO 대기) */
  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adc_dma_buf, ADC_DMA_BUF_LEN) != HAL_OK)
  {
    Error_Handler();
  }

  /* TIM3 시작 -> 1 kHz (1 ms 주기) Update TRGO 발생 */
  if (HAL_TIM_Base_Start(&htim3) != HAL_OK)
  {
    Error_Handler();
  }

  uint32_t last_stat_tick = HAL_GetTick();
  GPIO_PinState prev_b1_state = HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin);
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    HAL_IWDG_Refresh(&hiwdg);

    if (iwdg_hang_request != 0U)
    {
      iwdg_hang_request = 0U;
      printf("[IWDG] Simulating system hang... Expect reset in ~1.0 s\r\n");

      /* 정확한 1주기(~1.0s) 실측을 위해 직전에 1회 refresh 후 PA5 HIGH 고정 + 무한루프 진입 */
      HAL_IWDG_Refresh(&hiwdg);
      __disable_irq();
      HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin, GPIO_PIN_SET);
      while (1)
      {
      }
    }

    GPIO_PinState curr_b1_state = HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin);
    if ((prev_b1_state == GPIO_PIN_RESET) && (curr_b1_state == GPIO_PIN_SET))
    {
      pa5_mode_toggle_req = 1U;
    }
    prev_b1_state = curr_b1_state;

    uint32_t now = HAL_GetTick();
    if (pa5_mode_toggle_req != 0U)
    {
      pa5_mode_toggle_req = 0U;
      if ((now - last_btn_tick) >= 200U)
      {
        last_btn_tick = now;
        pa5_sampling_toggle_mode = (uint8_t)(!pa5_sampling_toggle_mode);
        led_pwm_tick = 0U;
        printf("[MODE] PA5(LD2) -> %s\r\n",
               (pa5_sampling_toggle_mode != 0U) ? "1kHz Sampling Toggle (AD2 Measure)" : "PWM Brightness");
      }
    }

    if ((now - last_stat_tick) >= STAT_PRINT_MS)
    {
      last_stat_tick = now;

      uint16_t avg  = adc_avg_val;
      uint32_t cnt  = adc_sample_cnt;
      uint32_t mv   = ((uint32_t)avg * 3300UL) / 4095UL;
      uint32_t ccr1 = __HAL_TIM_GET_COMPARE(&htim1, TIM_CHANNEL_1);
      uint32_t duty = (ccr1 * 100UL + (PWM_PERIOD_COUNTS / 2UL)) / PWM_PERIOD_COUNTS;

      printf("[STAT] cnt=%lu | ADC=%4u (%4lu mV) | PWM=%3lu%% (CCR1=%4lu)\r\n",
             cnt, avg, mv, duty, ccr1);
    }

    HAL_Delay(50);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
static void ADC_ProcessSample(uint16_t sample)
{
  adc_raw_latest = sample;

  adc_ring_sum -= adc_ring[adc_ring_idx];
  adc_ring[adc_ring_idx] = sample;
  adc_ring_sum += sample;
  adc_ring_idx = (uint8_t)((adc_ring_idx + 1U) % ADC_AVG_WINDOW);

  uint16_t avg = (uint16_t)(adc_ring_sum / ADC_AVG_WINDOW);
  adc_avg_val = avg;
  adc_sample_cnt++;

  /* ADC 이동평균(0~4095) -> TIM1 CH1 PWM 듀티(0~100%, CCR1 0~3600) 실시간 반영 */
  uint32_t ccr1 = ((uint32_t)avg * PWM_PERIOD_COUNTS + 2047UL) / 4095UL;
  if (ccr1 > PWM_PERIOD_COUNTS)
  {
    ccr1 = PWM_PERIOD_COUNTS;
  }
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, ccr1);

  /* PA5(LD2): 기본은 PWM 듀티 비례 밝기 제어, B1 전환 시 1kHz 샘플링 토글(에지 간격 1ms) 출력 */
  if (pa5_sampling_toggle_mode != 0U)
  {
    HAL_GPIO_TogglePin(LD2_GPIO_Port, LD2_Pin);
  }
  else
  {
    uint8_t led_on_ticks = (uint8_t)(((uint32_t)ccr1 * LED_PWM_PERIOD_MS + (PWM_PERIOD_COUNTS / 2U)) / PWM_PERIOD_COUNTS);
    HAL_GPIO_WritePin(LD2_GPIO_Port, LD2_Pin,
                      (led_pwm_tick < led_on_ticks) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    led_pwm_tick = (uint8_t)((led_pwm_tick + 1U) % LED_PWM_PERIOD_MS);
  }
}

void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    ADC_ProcessSample(adc_dma_buf[0]);
  }
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    ADC_ProcessSample(adc_dma_buf[1]);
  }
}

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == B1_Pin)
  {
    pa5_mode_toggle_req = 1U;
  }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART2)
  {
    if ((uart_rx_byte == 's') || (uart_rx_byte == 'S'))
    {
      iwdg_hang_request = 1U;
    }
    else if ((uart_rx_byte == 'm') || (uart_rx_byte == 'M'))
    {
      pa5_mode_toggle_req = 1U;
    }
    (void)HAL_UART_Receive_IT(&huart2, &uart_rx_byte, 1U);
  }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART2)
  {
    __HAL_UART_CLEAR_OREFLAG(huart);
    (void)HAL_UART_Receive_IT(&huart2, &uart_rx_byte, 1U);
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
