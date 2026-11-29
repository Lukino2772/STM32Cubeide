/* USER CODE BEGIN Header */
/**
  * @file    main.c
  * @brief   Snake game for STM32F411CEU6 + bare 1588BS 8x8 matrix.
  *
  * Matrix wiring used by this project:
  *   Rows (common anodes): R1=PA7, R2=PA6, R3=PA5, R4=PA4, R5=PA3, R6=PA2, R7=PA1, R8=PA0
  *   Columns (cathodes):   C8=PB9, C7=PB8, C6=PB7, C5=PB6, C4=PB5, C3=PB4, C2=PB3, C1=PA15
  *   Place one 1k resistor in series with EACH of the 8 cathode/column lines.
  *
  * Joystick:
  *   VRx -> PB0 / ADC1_IN8
  *   VRy -> PB1 / ADC1_IN9
  *   SW  -> PB10 (active-low, internal pull-up)
  *
  * 1588BS is common-anode: selected row HIGH, selected column LOW.
  * Confirm the physical matrix pin-to-row/column mapping before powering it.
  */
/* USER CODE END Header */

#include "main.h"
#include "ledmatrix8x8.h"
#include <stdint.h>
#include <stdbool.h>

ADC_HandleTypeDef hadc1;
TIM_HandleTypeDef htim2;

#define JOY_LOW_THRESHOLD       1200U
#define JOY_HIGH_THRESHOLD      2900U
#define GAME_STEP_MS            230U
#define BUTTON_DEBOUNCE_MS      35U

/* The reference driver owns the frame buffer and multiplexing state. */
static pd_led8_t matrix;
static pd_led8_frame_t matrixFrame;

typedef enum {
    STATE_STARTUP = 0,
    STATE_MENU,
    STATE_PLAYING,
    STATE_GAME_OVER
} GameState;

typedef enum {
    DIR_UP = 0,
    DIR_RIGHT,
    DIR_DOWN,
    DIR_LEFT
} Direction;

static GameState gameState = STATE_STARTUP;
static uint8_t snakeX[64];
static uint8_t snakeY[64];
static uint8_t snakeLength = 3;
static uint8_t foodX = 5;
static uint8_t foodY = 3;
static Direction direction = DIR_RIGHT;
static uint32_t lastGameStep = 0;
static uint32_t randomState = 0xA53C91E7U;
static uint8_t buttonLatched = 0;
static uint32_t lastButtonChange = 0;
static GPIO_PinState lastRawButton = GPIO_PIN_SET;

/* Forward declarations. */
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_ADC1_Init(void);
static void MX_TIM2_Init(void);
static void Matrix_SetPixel(uint8_t x, uint8_t y, uint8_t on);
static void Matrix_Clear(void);
static void Matrix_Show(const uint8_t image[8]);
static void Matrix_Init(void);
static void Matrix_Service(void);
static void Matrix_WaitMs(uint32_t durationMs);
static void Matrix_Refresh(void);
static uint8_t Matrix_ReverseBits(uint8_t value);
static void Startup_Animation(void);
static void Show_Menu(void);
static void Start_Game(void);
static void Game_Update(void);
static void Game_Render(void);
static void Game_Over(void);
static void Joystick_Update(void);
static uint16_t ADC_ReadChannel(uint32_t channel);
static uint8_t Button_PressedEvent(void);
static uint32_t Random_Next(void);
static void Food_Spawn(void);
static uint8_t Snake_Contains(uint8_t x, uint8_t y);
static void Matrix_PinPairTest(void);

int main(void)
{
    HAL_Init();
    SystemClock_Config();

    MX_GPIO_Init();
    MX_ADC1_Init();

    /* Temporary joystick-controlled diagnostic for matrix pins 9..16. */
    Matrix_PinPairTest();

    MX_TIM2_Init();

    Matrix_Init();

    /* The display is serviced continuously, including during animations. */
    Startup_Animation();
    Show_Menu();

    uint32_t lastJoystickPoll = HAL_GetTick();
    while (1) {
        Matrix_Service();

        uint32_t now = HAL_GetTick();
        uint8_t pressed = Button_PressedEvent();

        if (gameState == STATE_MENU) {
            if (pressed) {
                Start_Game();
            }
        } else if (gameState == STATE_PLAYING) {
            if ((now - lastJoystickPoll) >= 25U) {
                lastJoystickPoll = now;
                Joystick_Update();
            }
            if ((now - lastGameStep) >= GAME_STEP_MS) {
                lastGameStep = now;
                Game_Update();
                if (gameState == STATE_PLAYING) {
                    Game_Render();
                }
            }
        } else if (gameState == STATE_GAME_OVER) {
            if (pressed) {
                Start_Game();
            }
        }

        /* No sleep here: the matrix driver needs frequent service calls. */
    }
}

/* ------------------------- Physical pin pair test ------------------------- */

/* Joystick-controlled pair test.
   Physical matrix pin 2 is connected to PB3. Move the joystick LEFT/RIGHT
   to select physical pins 9..16, mapped in order to PA7..PA0.
   The selected pair stays energized so the user can identify its LED.
   Keep the 1k resistor in series with PB3. */
static void Matrix_PinPairTest(void)
{
    static const uint16_t rowPins[8] = {
        GPIO_PIN_7, GPIO_PIN_6, GPIO_PIN_5, GPIO_PIN_4,
        GPIO_PIN_3, GPIO_PIN_2, GPIO_PIN_1, GPIO_PIN_0
    };

    const uint16_t allRows = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 |
        GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7;
    const uint16_t otherColumns = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 |
        GPIO_PIN_6 | GPIO_PIN_8 | GPIO_PIN_9;

    uint8_t selected = 0U; /* selected=0 means physical pin 9 */
    uint8_t stickReady = 1U;

    /* Physical matrix pin 6 is fixed LOW on PB7; all other columns stay HIGH. */
    HAL_GPIO_WritePin(GPIOA, allRows, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOB, otherColumns, GPIO_PIN_SET);

    while (1) {
        uint16_t x = ADC_ReadChannel(ADC_CHANNEL_8);
        /* One step per movement. Return the stick to centre before
           selecting another pin, so holding it does not skip candidates. */
        if ((x >= JOY_LOW_THRESHOLD) && (x <= JOY_HIGH_THRESHOLD)) {
            stickReady = 1U;
        } else if (stickReady != 0U) {
            if (x < JOY_LOW_THRESHOLD) {
                selected = (uint8_t)((selected + 7U) & 7U);
            } else {
                selected = (uint8_t)((selected + 1U) & 7U);
            }
            stickReady = 0U;
        }

        /* Only physical pin 6 (PB7) and selected pin 9..16 are active. */
        HAL_GPIO_WritePin(GPIOA, allRows, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOB, GPIO_PIN_7, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(GPIOA, rowPins[selected], GPIO_PIN_SET);

        HAL_Delay(20U);
    }
}

/* ----------------------------- Matrix adapter ------------------------------ */

/* Driver pixel bit 0 is the leftmost pixel.
   The user's physical wiring is C8..C1 from left to right. */
static void Matrix_WriteRows(void *context, uint8_t physicalLevels)
{
    (void)context;
    uint32_t setMask = 0U;

    for (uint8_t i = 0U; i < 8U; i++) {
        if ((physicalLevels & (uint8_t)(1U << i)) != 0U) {
            setMask |= (uint32_t)(1U << (7U - i)); /* R1=PA7 ... R8=PA0 */
        }
    }

    const uint32_t usedMask = 0x00FFU;
    GPIOA->BSRR = setMask | ((usedMask & ~setMask) << 16U);
}

static void Matrix_WriteColumns(void *context, uint8_t physicalLevels)
{
    (void)context;
    uint32_t setB = 0U;
    uint32_t setA = 0U;

    for (uint8_t i = 0U; i < 8U; i++) {
        const uint8_t high = (uint8_t)(physicalLevels & (uint8_t)(1U << i));
        if (i < 7U) {
            const uint32_t pin = (uint32_t)(1U << (9U - i)); /* C8=PB9 ... C2=PB3 */
            if (high != 0U) setB |= pin;
        } else if (high != 0U) {
            setA |= GPIO_PIN_15; /* C1=PA15 */
        }
    }

    const uint32_t usedB = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 |
                           GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9;
    GPIOB->BSRR = setB | ((usedB & ~setB) << 16U);
    GPIOA->BSRR = setA | ((uint32_t)GPIO_PIN_15 & ~setA) << 16U;
}

static void Matrix_Init(void)
{
    const pd_led8_gpio_t config = {
        NULL,
        Matrix_WriteRows,
        Matrix_WriteColumns,
        true,       /* selected common-anode row is HIGH */
        false,      /* selected cathode column is LOW */
        1000U,      /* one row slot = 1 ms */
        20U         /* break-before-make blanking interval */
    };

    if (HAL_TIM_Base_Start(&htim2) != HAL_OK) Error_Handler();
    if (pd_led8_init(&matrix, &config) != PD_OK) Error_Handler();
    if (pd_led8_brightness(&matrix, 255U) != PD_OK) Error_Handler();
    if (pd_led8_start(&matrix, TIM2->CNT) != PD_OK) Error_Handler();
}

static void Matrix_Service(void)
{
    if (pd_led8_service(&matrix, TIM2->CNT) != PD_OK) Error_Handler();
}

static void Matrix_Refresh(void)
{
    if (pd_led8_present(&matrix, &matrixFrame) != PD_OK) Error_Handler();
}

static void Matrix_Clear(void)
{
    if (pd_led8_clear(&matrixFrame, false) != PD_OK) Error_Handler();
    Matrix_Refresh();
}

static void Matrix_SetPixel(uint8_t x, uint8_t y, uint8_t on)
{
    if (pd_led8_pixel(&matrixFrame, x, y, on != 0U) != PD_OK) return;
}

static uint8_t Matrix_ReverseBits(uint8_t value)
{
    uint8_t reversed = 0U;
    for (uint8_t bit = 0U; bit < 8U; bit++) {
        if ((value & (uint8_t)(1U << bit)) != 0U) {
            reversed |= (uint8_t)(1U << (7U - bit));
        }
    }
    return reversed;
}

static void Matrix_Show(const uint8_t image[8])
{
    for (uint8_t y = 0U; y < 8U; y++) {
        matrixFrame.row[y] = Matrix_ReverseBits(image[y]);
    }
    Matrix_Refresh();
}

static void Matrix_WaitMs(uint32_t durationMs)
{
    const uint32_t start = HAL_GetTick();
    while ((HAL_GetTick() - start) < durationMs) {
        Matrix_Service();
    }
}

/* ------------------------------ UI screens -------------------------------- */

static void Startup_Animation(void)
{
    static const uint8_t circleFrames[4][8] = {
        {0x00,0x00,0x18,0x18,0x18,0x18,0x00,0x00},
        {0x00,0x18,0x24,0x24,0x24,0x24,0x18,0x00},
        {0x3C,0x42,0x81,0x81,0x81,0x81,0x42,0x3C},
        {0x00,0x18,0x24,0x42,0x42,0x24,0x18,0x00}
    };

    for (uint8_t repeat = 0; repeat < 2; repeat++) {
        for (uint8_t f = 0; f < 4; f++) {
            Matrix_Show(circleFrames[f]);
            Matrix_WaitMs(180U);
        }
        for (int8_t f = 2; f >= 0; f--) {
            Matrix_Show(circleFrames[(uint8_t)f]);
            Matrix_WaitMs(180U);
        }
    }
}

static void Show_Menu(void)
{
    /* Right-pointing PLAY triangle. Press joystick SW to start. */
    static const uint8_t playIcon[8] = {
        0x00, 0x40, 0x60, 0x70, 0x78, 0x70, 0x60, 0x40
    };
    Matrix_Show(playIcon);
    gameState = STATE_MENU;
}

/* ------------------------------- Snake game ------------------------------- */

static void Start_Game(void)
{
    snakeLength = 3;
    snakeX[0] = 3; snakeY[0] = 4;
    snakeX[1] = 2; snakeY[1] = 4;
    snakeX[2] = 1; snakeY[2] = 4;
    direction = DIR_RIGHT;
    randomState ^= HAL_GetTick() + 0x9E3779B9U;
    Food_Spawn();
    lastGameStep = HAL_GetTick();
    gameState = STATE_PLAYING;
    Game_Render();
}

static void Game_Update(void)
{
    uint8_t nextX = snakeX[0];
    uint8_t nextY = snakeY[0];

    switch (direction) {
        case DIR_UP:    if (nextY == 0U) { Game_Over(); return; } nextY--; break;
        case DIR_RIGHT: if (nextX == 7U) { Game_Over(); return; } nextX++; break;
        case DIR_DOWN:  if (nextY == 7U) { Game_Over(); return; } nextY++; break;
        case DIR_LEFT:  if (nextX == 0U) { Game_Over(); return; } nextX--; break;
        default: break;
    }

    uint8_t eating = (uint8_t)((nextX == foodX) && (nextY == foodY));
    uint8_t collisionLimit = snakeLength;
    if (!eating && collisionLimit > 0U) collisionLimit--;

    for (uint8_t i = 0; i < collisionLimit; i++) {
        if ((snakeX[i] == nextX) && (snakeY[i] == nextY)) {
            Game_Over();
            return;
        }
    }

    if (eating && snakeLength < 64U) {
        snakeLength++;
    }

    for (int16_t i = (int16_t)snakeLength - 1; i > 0; i--) {
        snakeX[i] = snakeX[i - 1];
        snakeY[i] = snakeY[i - 1];
    }
    snakeX[0] = nextX;
    snakeY[0] = nextY;

    if (eating) Food_Spawn();
}

static void Game_Render(void)
{
    Matrix_Clear();

    /* Food blinks slowly using the HAL millisecond tick. */
    if ((HAL_GetTick() / 250U) & 1U) {
        Matrix_SetPixel(foodX, foodY, 1);
    }

    for (uint8_t i = 0; i < snakeLength; i++) {
        Matrix_SetPixel(snakeX[i], snakeY[i], 1);
    }
    Matrix_Refresh();
}

static void Game_Over(void)
{
    static const uint8_t gameOverIcon[8] = {
        0x81,0x42,0x24,0x18,0x18,0x24,0x42,0x81
    };
    Matrix_Show(gameOverIcon);
    gameState = STATE_GAME_OVER;
}

static void Joystick_Update(void)
{
    uint16_t x = ADC_ReadChannel(ADC_CHANNEL_8);
    uint16_t y = ADC_ReadChannel(ADC_CHANNEL_9);

    /* Change direction only when one axis clearly leaves its centre zone.
       Reversing directly into the neck is ignored. */
    Direction requested = direction;
    if (x < JOY_LOW_THRESHOLD) requested = DIR_LEFT;
    else if (x > JOY_HIGH_THRESHOLD) requested = DIR_RIGHT;
    else if (y < JOY_LOW_THRESHOLD) requested = DIR_UP;
    else if (y > JOY_HIGH_THRESHOLD) requested = DIR_DOWN;

    if ((uint8_t)((requested + 2U) & 3U) != (uint8_t)direction) {
        direction = requested;
    }
}

static uint16_t ADC_ReadChannel(uint32_t channel)
{
    ADC_ChannelConfTypeDef config = {0};
    config.Channel = channel;
    config.Rank = 1;
    config.SamplingTime = ADC_SAMPLETIME_84CYCLES;

    if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK) return 2048U;
    if (HAL_ADC_Start(&hadc1) != HAL_OK) return 2048U;

    uint16_t value = 2048U;
    if (HAL_ADC_PollForConversion(&hadc1, 1U) == HAL_OK) {
        value = (uint16_t)HAL_ADC_GetValue(&hadc1);
    }
    HAL_ADC_Stop(&hadc1);
    return value;
}

static uint8_t Button_PressedEvent(void)
{
    GPIO_PinState raw = HAL_GPIO_ReadPin(GPIOB, GPIO_PIN_10);
    uint32_t now = HAL_GetTick();

    if (raw != lastRawButton) {
        lastRawButton = raw;
        lastButtonChange = now;
    }

    if ((now - lastButtonChange) >= BUTTON_DEBOUNCE_MS) {
        if ((raw == GPIO_PIN_RESET) && (buttonLatched == 0U)) {
            buttonLatched = 1U;
            return 1U;
        }
        if (raw == GPIO_PIN_SET) {
            buttonLatched = 0U;
        }
    }
    return 0U;
}

static uint32_t Random_Next(void)
{
    randomState = randomState * 1664525U + 1013904223U;
    return randomState;
}

static uint8_t Snake_Contains(uint8_t x, uint8_t y)
{
    for (uint8_t i = 0; i < snakeLength; i++) {
        if ((snakeX[i] == x) && (snakeY[i] == y)) return 1U;
    }
    return 0U;
}

static void Food_Spawn(void)
{
    if (snakeLength >= 64U) {
        Game_Over();
        return;
    }

    uint8_t attempts = 0;
    do {
        uint32_t r = Random_Next();
        foodX = (uint8_t)(r & 7U);
        foodY = (uint8_t)((r >> 8) & 7U);
        attempts++;
    } while (Snake_Contains(foodX, foodY) && attempts < 100U);
}

/* ----------------------------- CubeMX setup ------------------------------- */

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_NONE;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) Error_Handler();

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV1;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0) != HAL_OK) Error_Handler();
}

static void MX_ADC1_Init(void)
{
    hadc1.Instance = ADC1;
    hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV2;
    hadc1.Init.Resolution = ADC_RESOLUTION_12B;
    hadc1.Init.ScanConvMode = DISABLE;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
    hadc1.Init.NbrOfConversion = 1;
    hadc1.Init.DMAContinuousRequests = DISABLE;
    hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) Error_Handler();

    ADC_ChannelConfTypeDef config = {0};
    config.Channel = ADC_CHANNEL_8;
    config.Rank = 1;
    config.SamplingTime = ADC_SAMPLETIME_84CYCLES;
    if (HAL_ADC_ConfigChannel(&hadc1, &config) != HAL_OK) Error_Handler();
}

static void MX_TIM2_Init(void)
{
    TIM_ClockConfigTypeDef clockSource = {0};
    TIM_MasterConfigTypeDef master = {0};

    htim2.Instance = TIM2;
    /* HSI=16 MHz, APB1 prescaler=1 => TIM2 counter runs at 1 MHz.
       The LED matrix library reads this free-running 32-bit counter. */
    htim2.Init.Prescaler = 15;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = 0xFFFFFFFFU;
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim2) != HAL_OK) Error_Handler();

    clockSource.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
    if (HAL_TIM_ConfigClockSource(&htim2, &clockSource) != HAL_OK) Error_Handler();

    master.MasterOutputTrigger = TIM_TRGO_RESET;
    master.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &master) != HAL_OK) Error_Handler();
}

static void MX_GPIO_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* Safe idle for common-anode matrix: rows LOW, cathode columns HIGH. */
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
                      GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_15, GPIO_PIN_SET);
    HAL_GPIO_WritePin(GPIOB, GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 |
                      GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9, GPIO_PIN_SET);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7 |
               GPIO_PIN_15;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOA, &gpio);

    gpio.Pin = GPIO_PIN_3 | GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_6 |
               GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &gpio);

    gpio.Pin = GPIO_PIN_10;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(GPIOB, &gpio);
}

void Error_Handler(void)
{
    __disable_irq();
    while (1) { }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    (void)file;
    (void)line;
}
#endif
