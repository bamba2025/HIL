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
#include "dac.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdbool.h>
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
#define UART_BUFFER_SIZE 32
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
char     rx_char;                       // Dernier caractère reçu (USART2) via réception IT (1 octet).
char     uart_rx_buffer[UART_BUFFER_SIZE]; // Tampon de ligne pour accumuler les caractères jusqu'à fin de ligne ('\r' ou '\n').
uint8_t  uart_rx_index = 0;             // Index courant d'écriture dans 'uart_rx_buffer' (protégé ailleurs contre dépassement).

/* --- Variables PWM Capture --- */
volatile uint32_t last_rising = 0;      // Timestamp (compteur TIM) du dernier front montant capturé (CH1). 'volatile' car maj en ISR.
volatile uint32_t period_us = 0;        // Période entre deux fronts montants (en ticks ou µs selon config du timer, ex. 1 tick = 1 µs).
volatile uint32_t t_high = 0;           // Durée à l'état haut (temps entre front montant CH1 et front descendant CH2).
volatile float    frequency_Hz = 0;     // Fréquence calculée à partir de 'period_us' (f = 1/T). 0 si période non valide.
volatile float    duty_cycle = 0.0f;    // Rapport cyclique (%) = (t_high / period_us) * 100.0f. 'volatile' car maj en ISR.

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
/* === TIM3 Capture Callback === */
void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM3)  // Vérifie que l'IT provient bien de TIM3 (timer utilisé en Input Capture)
    {
        if (htim->Channel == HAL_TIM_ACTIVE_CHANNEL_1) // Front montant capturé sur CH1 (repère de période)
        {
            uint32_t rising = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_1); // Lit CCR1 (valeur capturée à ce front)

            // Calcule la période en "ticks" du timer en gérant le débordement 16 bits (0..65535)
            if (rising >= last_rising)
                period_us = rising - last_rising;                      // Pas de wrap: delta direct
            else
                period_us = (65535 - last_rising + rising + 1);        // Wrap: ajoute la portion jusqu'à 0 puis rising

            last_rising = rising;                                      // Mémorise la dernière position de front montant

            // Convertit en fréquence si la période est non nulle.
            // NOTE: 'period_us' est supposé en microsecondes si le timer est cadencé à 1 MHz (1 tick = 1 µs).
            if (period_us != 0)
                frequency_Hz = 1000000.0f / period_us;                 // f = 1 / T (T en µs -> f en Hz)
        }
        else if (htim->Channel == HAL_TIM_ACTIVE_CHANNEL_2) // Front descendant capturé sur CH2 (mesure du temps haut)
        {
            uint32_t falling = HAL_TIM_ReadCapturedValue(htim, TIM_CHANNEL_2); // Lit CCR2 (valeur capturée à ce front)

            // Durée à l'état haut: temps entre le dernier front montant (CH1) et ce front descendant (CH2)
            if (falling >= last_rising)
                t_high = falling - last_rising;                         // Pas de wrap
            else
                t_high = (65535 - last_rising + falling + 1);           // Wrap 16 bits

            // Duty cycle (%) = (temps haut / période) * 100
            if (period_us != 0)
                duty_cycle = ((float)t_high / period_us) * 100.0f;      // Duty en pourcentage (0..100)
        }
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2)  // Vérifie que l'IT provient bien de l'USART2
    {
        // Fin de ligne reçue ? (retour chariot '\r' ou saut de ligne '\n')
        if (rx_char == '\r' || rx_char == '\n')
        {
            uart_rx_buffer[uart_rx_index] = '\0'; // Termine la chaîne (C-string)

            if (strncmp(uart_rx_buffer, "GET", 3) == 0) // Commande "GET" (LabVIEW demande les mesures)
            {
                // Réponse vers LabVIEW: "duty,frequency\r\n" avec deux décimales
                char response[64];
                snprintf(response, sizeof(response), "%.2f,%.2f\r\n", duty_cycle, frequency_Hz);

                // Envoi bloquant (OK pour debug; à éviter en ISR pour gros débits -> préférer IT/DMA + buffer)
                HAL_UART_Transmit(&huart2, (uint8_t*)response, strlen(response), HAL_MAX_DELAY);
            }
            else
            {
                // Sinon, on considère que la ligne est une valeur float à envoyer au DAC
                // Remplace virgule par point pour gérer "1,23" -> "1.23"
                for (int i = 0; i < uart_rx_index; i++)
                    if (uart_rx_buffer[i] == ',') uart_rx_buffer[i] = '.';

                float val = 0.0f;
                if (sscanf(uart_rx_buffer, "%f", &val) == 1) // Parse la valeur float
                {
                    // Saturation dans l'intervalle [-1.0 ; +1.0]
                    if (val < -1.0f) val = -1.0f;
                    if (val >  1.0f) val =  1.0f;

                    // Normalisation [-1..+1] -> [0..1]
                    float normalized = (val + 1.0f) / 2.0f;

                    // Mise à l'échelle pour DAC 12 bits [0..4095]
                    uint32_t dac_val = (uint32_t)(normalized * 4095.0f);

                    // Ecrit la valeur sur DAC CH1 (alignement 12 bits à droite)
                    HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_1, DAC_ALIGN_12B_R, dac_val);

                    HAL_GPIO_TogglePin(GPIOA, GPIO_PIN_5); // LED debug: feedback visuel à la réception valide
                }
            }

            // Réinitialise l’index et nettoie le tampon pour la prochaine ligne
            uart_rx_index = 0;
            memset(uart_rx_buffer, 0, sizeof(uart_rx_buffer));
        }
        else
        {
            // Accumule les caractères tant qu'on ne dépasse pas la taille du buffer (-1 pour le '\0' final)
            if (uart_rx_index < sizeof(uart_rx_buffer) - 1)
                uart_rx_buffer[uart_rx_index++] = rx_char;
        }

        // Relance immédiatement la réception du prochain caractère en interruption
        HAL_UART_Receive_IT(&huart2, (uint8_t*)&rx_char, 1);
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

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_USART2_UART_Init();
  MX_DAC1_Init();
  MX_TIM3_Init();
  /* USER CODE BEGIN 2 */
  HAL_DAC_Start(&hdac1, DAC_CHANNEL_1);                         // Active le DAC (canal 1) pour pouvoir sortir la tension analogique (GPIO en mode analog.).
  HAL_UART_Receive_IT(&huart2, (uint8_t*)&rx_char, 1);           // Arme la réception UART en IT d'1 octet dans rx_char ; la callback relancera la réception.

  HAL_TIM_IC_Start_IT(&htim3, TIM_CHANNEL_1);  // Front montant   // Démarre l'Input Capture TIM3 CH1 (fronts montants) -> repère de période (CCR1, callback).
  HAL_TIM_IC_Start_IT(&htim3, TIM_CHANNEL_2);  // Front descendant // Démarre l'Input Capture TIM3 CH2 (fronts descendants) -> mesure du temps haut (CCR2, callback).
  // NOTE: pour que 'period_us' soit bien en µs, TIM3 doit être cadencé à 1 MHz (prescaler configuré en conséquence).
  //uint16_t play_index = 0;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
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
