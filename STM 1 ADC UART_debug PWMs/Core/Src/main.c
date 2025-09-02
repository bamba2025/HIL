/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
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
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include <stdio.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
/* Variables globales */
volatile uint32_t adc_value = 0;   // Dernière mesure brute ADC (12 bits). 'volatile' car modifiée en IT (callback).
volatile float voltage = 0;        // Tension convertie en Volts depuis adc_value. 'volatile' pour éviter l'optimisation.
char msg[64];                      // Petit buffer d'affichage pour l'UART (attention à ne pas dépasser 63 chars + '\0').

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef* hadc)
{
    // Callback appelée à la fin d'une conversion ADC démarrée en mode IT via HAL_ADC_Start_IT().
    if (hadc->Instance == ADC1)    // On s'assure que c'est bien l'ADC1 qui a déclenché l'IT.
    {
        // Lecture de la valeur brute ADC (registre DR via HAL).
        adc_value = HAL_ADC_GetValue(hadc);

        // Conversion en tension (3.3V max, 12 bits -> 0..4095).
        voltage = ((float)adc_value / 4095.0f) * 3.3f;

        // Mise à jour du rapport PWM (TIM1_CH1 sur PA8)
        // On mappe la valeur ADC (0..4095) sur la plage du compteur (0..ARR).
        uint32_t pwm_max = __HAL_TIM_GET_AUTORELOAD(&htim1);  // généralement 999 si prescaler/ARR configurés pour 1 kHz
        uint32_t duty = (adc_value * pwm_max) / 4095;         // ATTENTION: si ARR==0, duty restera 0 (cas rare mais à connaître)
        float duty_percent = ((float)duty / (float)pwm_max) * 100.0f; // Pour debug/affichage (0..100%)

        __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, duty);   // Ecrit CCR1 => met à jour le duty du PWM sur PA8.

        // Envoi UART : Affichage de toutes les infos
        // REMARQUE: HAL_UART_Transmit est bloquant; OK pour debug, à éviter dans une ISR si débit important (préférer IT/DMA + buffer).
        sprintf(msg, "ADC = %lu | V = %.2f V | PWM = %lu / %lu (%.1f%%)\r\n",
                adc_value, voltage, duty, pwm_max, duty_percent);
        HAL_UART_Transmit(&huart2, (uint8_t*)msg, strlen(msg), HAL_MAX_DELAY);

        // Clignotement LED debug (désactivé ici pour garder l'ISR la plus courte possible)
        //HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);

        // Relance ADC non nécessaire ici: on déclenche la conversion dans la boucle while(1).
        // HAL_ADC_Start_IT(hadc); // relancer ADC
    }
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

   MX_GPIO_Init();         // GPIO (LED PA5, etc.)
   MX_USART2_UART_Init();  // UART2 (PA2/PA3) pour logs/debug
   MX_ADC1_Init();         // ADC1 (12 bits)
   MX_TIM1_Init();         // TIM1 (timer avancé) pour PWM sur PA8 (CH1)
  /* USER CODE BEGIN 2 */
  //HAL_ADC_Start_IT(&hadc1);
  //HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);


   HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1);     // Démarre la sortie PWM sur TIM1 CH1 (PA8)

  //__HAL_TIM_MOE_ENABLE(&htim1);

  //__HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, 500); // 50% duty

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
      HAL_ADC_Start_IT(&hadc1);      // Déclenche une conversion ADC en mode IT (la callback fera le traitement)
      HAL_Delay(1);                  // Délai ~1 ms entre conversions (⚠ commentaire original disait 100 ms)
                                     // => règle grossièrement la fréquence d'échantillonnage (~1 kHz ici)
      // Clignotement LED debug (heartbeat pour visualiser que la boucle tourne)
      HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5);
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

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 10;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV7;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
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
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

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

#ifdef  USE_FULL_ASSERT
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
