/* Pin allocation: supplied wiring plan, sections 04 and 07.
   Timer/USART bindings use the supplied ST firmware library V1.0. */
#include "station.h"
#include "site_profile.h"

volatile u32 station_ms;

/* TRIG pins are on GPIOC. ECHO inputs use the default timer pin mapping
   in the STM32F103x8/xB datasheet. Row order also defines the five RAW columns. */
typedef struct {
    u16 trigger_pin;
    GPIO_TypeDef *echo_port;
    u16 echo_pin;
    TIM_TypeDef *timer;
    u8 channel;
} SensorPins;

static const SensorPins sensor_pins[SENSOR_COUNT] = {
    {GPIO_Pin_8,  GPIOA, GPIO_Pin_0, TIM2, TIM_Channel_1}, /* S1 */
    {GPIO_Pin_9,  GPIOA, GPIO_Pin_1, TIM2, TIM_Channel_2}, /* S2 */
    {GPIO_Pin_10, GPIOA, GPIO_Pin_2, TIM2, TIM_Channel_3}, /* S3 */
    {GPIO_Pin_11, GPIOA, GPIO_Pin_3, TIM2, TIM_Channel_4}, /* S4 */
    {GPIO_Pin_12, GPIOB, GPIO_Pin_6, TIM4, TIM_Channel_1}  /* S5 */
};

static const u16 keypad_rows[] = {GPIO_Pin_7, GPIO_Pin_4, GPIO_Pin_5, GPIO_Pin_6};
static const u16 keypad_columns[] = {GPIO_Pin_5, GPIO_Pin_8, GPIO_Pin_9};
static const u16 alarm_button_pins[] = {GPIO_Pin_0, GPIO_Pin_1}; /* Physical buttons 0 and 1. */

static TIM_TypeDef *capture_timer;
static u8 channel;
static u16 capture_it, overcapture_flag;
enum CaptureState { IDLE, RISING, FALLING, COMPLETE, PIN_HIGH, TRIGGER_FAILED, OVERCAPTURE };
static volatile enum CaptureState capture_state;
static volatile u16 rise, pulse;
static const char *last_echo = "NOT_SAMPLED";
static u16 piezo_frequency;

void gpio_mode(GPIO_TypeDef *port, u16 pins, GPIOMode_TypeDef mode)
{
    GPIO_InitTypeDef config;
    config.GPIO_Pin = pins;
    config.GPIO_Mode = mode;
    config.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(port, &config);
}

void enable_irq(u8 channel_number, u8 priority)
{
    NVIC_InitTypeDef nvic;
    nvic.NVIC_IRQChannel = channel_number;
    nvic.NVIC_IRQChannelPreemptionPriority = priority;
    nvic.NVIC_IRQChannelSubPriority = 0;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
}

static void timer_base(TIM_TypeDef *timer, u16 prescaler, u16 reload)
{
    TIM_TimeBaseInitTypeDef base;
    TIM_TimeBaseStructInit(&base);
    base.TIM_Prescaler = prescaler;
    base.TIM_Period = reload;
    TIM_TimeBaseInit(timer, &base);
    TIM_GenerateEvent(timer, TIM_EventSource_Update); /* latch PSC immediately */
}

static void s5_capture_init(void)
{
    TIM_ICInitTypeDef input;
    TIM_ICStructInit(&input);
    input.TIM_ICMode = TIM_ICMode_ICAP;
    input.TIM_Channel = TIM_Channel_1;
    input.TIM_ICPolarity = TIM_ICPolarity_Rising;
    input.TIM_ICSelection = TIM_ICSelection_DirectTI;
    TIM_ICInit(TIM4, &input);
    /* Both channels observe TI1 (PB6), so no IRQ has to switch polarity
       between the edges of a short ROOM echo. */
    input.TIM_Channel = TIM_Channel_2;
    input.TIM_ICPolarity = TIM_ICPolarity_Falling;
    input.TIM_ICSelection = TIM_ICSelection_IndirectTI;
    TIM_ICInit(TIM4, &input);
}

u8 servo_ready(void)
{
    return SITE_SERVO_CLOSED_US > 0 && SITE_SERVO_CLOSED_US < 20000
        && SITE_SERVO_OPEN_US > 0 && SITE_SERVO_OPEN_US < 20000
        && SITE_SERVO_CLOSED_US != SITE_SERVO_OPEN_US;
}

static void servo_init(u16 prescaler)
{
    TIM1_TimeBaseInitTypeDef base;
    TIM1_OCInitTypeDef oc;
    if (!servo_ready()) return; /* PA8 remains low until actual endpoints exist. */
    TIM1_TimeBaseStructInit(&base);
    base.TIM1_Prescaler = prescaler;
    base.TIM1_Period = 19999;
    TIM1_TimeBaseInit(&base);
    TIM1_OCStructInit(&oc);
    oc.TIM1_OCMode = TIM1_OCMode_PWM1;
    oc.TIM1_OutputState = TIM1_OutputState_Enable;
    oc.TIM1_Pulse = SITE_SERVO_CLOSED_US;
    TIM1_OC1Init(&oc);
    TIM1_OC1PreloadConfig(TIM1_OCPreload_Enable);
    TIM1_GenerateEvent(TIM1_EventSource_Update);
    gpio_mode(GPIOA, GPIO_Pin_8, GPIO_Mode_AF_PP);
    TIM1_CtrlPWMOutputs(ENABLE); /* advanced timer output enable (MOE) */
    TIM1_Cmd(ENABLE);
}

void servo_open(void)
{
    if (servo_ready()) TIM1_SetCompare1(SITE_SERVO_OPEN_US);
}

void station_hardware_init(void)
{
    RCC_ClocksTypeDef clock;
    TIM_OCInitTypeDef oc;
    u32 apb1_timer, apb2_timer;
    const u16 keypad_row_pins = keypad_rows[0] | keypad_rows[1] | keypad_rows[2] | keypad_rows[3];
    u8 i;
    RCC_GetClocksFreq(&clock);
    apb1_timer = clock.PCLK1_Frequency;
    if (apb1_timer != clock.HCLK_Frequency) apb1_timer *= 2;
    apb2_timer = clock.PCLK2_Frequency;
    if (apb2_timer != clock.HCLK_Frequency) apb2_timer *= 2;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO | RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOB |
        RCC_APB2Periph_GPIOC | RCC_APB2Periph_TIM1 | RCC_APB2Periph_USART1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2 | RCC_APB1Periph_TIM3 |
        RCC_APB1Periph_TIM4 | RCC_APB1Periph_USART3, ENABLE);
    /* The DFU bootloader can leave peripheral state behind. Bind S5 to PB6. */
    GPIO_PinRemapConfig(GPIO_Remap_TIM4, DISABLE);
    RCC_APB1PeriphResetCmd(RCC_APB1Periph_TIM4, ENABLE);
    RCC_APB1PeriphResetCmd(RCC_APB1Periph_TIM4, DISABLE);
    for (i = 0; i < SENSOR_COUNT; ++i) {
        GPIO_ResetBits(GPIOC, sensor_pins[i].trigger_pin);
        gpio_mode(GPIOC, sensor_pins[i].trigger_pin, GPIO_Mode_Out_PP);
        gpio_mode(sensor_pins[i].echo_port, sensor_pins[i].echo_pin, GPIO_Mode_IPD);
    }
    gpio_mode(GPIOA, GPIO_Pin_4 | GPIO_Pin_5 | GPIO_Pin_8, GPIO_Mode_Out_PP);
    gpio_mode(GPIOA, GPIO_Pin_6 | GPIO_Pin_9, GPIO_Mode_AF_PP);
    gpio_mode(GPIOB, GPIO_Pin_10, GPIO_Mode_AF_PP);
    gpio_mode(GPIOA, GPIO_Pin_10, GPIO_Mode_IN_FLOATING);
    gpio_mode(GPIOB, GPIO_Pin_11, GPIO_Mode_IN_FLOATING);
    gpio_mode(GPIOC, GPIO_Pin_0 | GPIO_Pin_1, GPIO_Mode_IPD);
    GPIO_ResetBits(GPIOC, GPIO_Pin_2 | GPIO_Pin_3);
    gpio_mode(GPIOC, GPIO_Pin_2 | GPIO_Pin_3, GPIO_Mode_Out_PP);
    gpio_mode(GPIOB, keypad_columns[0] | keypad_columns[1] | keypad_columns[2], GPIO_Mode_IPD);
    /* Inactive keypad rows float; active row drives high. This also avoids
       opposing push-pull outputs if multiple keys are pressed in one column. */
    gpio_mode(GPIOC, keypad_row_pins, GPIO_Mode_Out_OD);
    GPIO_SetBits(GPIOC, keypad_row_pins);
    gpio_mode(GPIOC, keypad_rows[0], GPIO_Mode_Out_PP);
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    timer_base(TIM2, (u16)(apb1_timer/1000000 - 1), 65535);
    timer_base(TIM4, (u16)(apb1_timer/1000000 - 1), 65535);
    s5_capture_init();
    TIM_Cmd(TIM2, ENABLE);
    TIM_Cmd(TIM4, ENABLE);
    enable_irq(TIM2_IRQChannel, 1);
    /* The supplied PIEZO main.c calls Change_FREQ(1024). Use that test tone
       on the wiring plan's PA6/TIM3_CH1 with an independently running PWM. */
    timer_base(TIM3, (u16)(apb1_timer/1000000 - 1), (u16)(1000000UL/1024 - 1));
    TIM_OCStructInit(&oc);
    oc.TIM_Channel = TIM_Channel_1;
    oc.TIM_OCMode = TIM_OCMode_PWM1;
    oc.TIM_Pulse = 0;
    TIM_OCInit(TIM3, &oc);
    TIM_Cmd(TIM3, ENABLE);
    servo_init((u16)(apb2_timer/1000000 - 1));
    serial_init();
    SysTick_CLKSourceConfig(SysTick_CLKSource_HCLK);
    SysTick_SetReload(clock.HCLK_Frequency/1000 - 1);
    SysTick_CounterCmd(SysTick_Counter_Clear);
    SysTick_ITConfig(ENABLE);
    SysTick_CounterCmd(SysTick_Counter_Enable);
}

void leds_set(u8 a, u8 b)
{
    GPIO_WriteBit(GPIOA, GPIO_Pin_4, a ? Bit_SET : Bit_RESET);
    GPIO_WriteBit(GPIOA, GPIO_Pin_5, b ? Bit_SET : Bit_RESET);
}

u8 alarm_button_presses(u32 now)
{
    enum { BUTTON_DEBOUNCE_MS = 25 };
    static struct {
        u32 changed;
        u8 observed, stable;
    } buttons[2];
    static u8 initialized;
    const u16 levels = GPIO_ReadInputData(GPIOC);
    u8 i, events = 0;
    for (i = 0; i < 2; ++i) {
        const u8 pressed = (levels & alarm_button_pins[i]) != 0;
        if (!initialized) {
            /* A button already held at power-on must be released first. */
            buttons[i].observed = buttons[i].stable = pressed;
        } else if (pressed != buttons[i].observed) {
            buttons[i].observed = pressed;
            buttons[i].changed = now;
        } else if (pressed != buttons[i].stable && now - buttons[i].changed >= BUTTON_DEBOUNCE_MS) {
            buttons[i].stable = pressed;
            if (pressed) events |= i == 0 ? ALARM_ZONE_1 : ALARM_ZONE_2;
        }
    }
    initialized = 1;
    return events;
}

void alarm_leds_set(u8 armed)
{
    GPIO_WriteBit(GPIOC, GPIO_Pin_2, (armed & ALARM_ZONE_1) ? Bit_SET : Bit_RESET);
    GPIO_WriteBit(GPIOC, GPIO_Pin_3, (armed & ALARM_ZONE_2) ? Bit_SET : Bit_RESET);
}

u8 alarm_gpio_levels(void)
{
    return (u8)(GPIO_ReadInputData(GPIOC) & (GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_2 | GPIO_Pin_3));
}

void piezo_set(u16 frequency_hz)
{
    u16 period;
    if (frequency_hz == piezo_frequency) return;
    piezo_frequency = frequency_hz;
    if (!frequency_hz) {
        TIM_SetCompare1(TIM3, 0);
        return;
    }
    period = (u16)(1000000UL / frequency_hz);
    TIM_SetAutoreload(TIM3, period - 1);
    TIM_SetCompare1(TIM3, period / 2);
    TIM_SetCounter(TIM3, 0);
}

char keypad_key(u32 now)
{
    static const char keys[4][3] = {
        {'1','2','3'}, {'4','5','6'}, {'7','8','9'}, {'*','0','#'}
    };
    static u8 row, count;
    static char frame_key, candidate, stable;
    static u32 last_tick;
    u16 cols;
    u8 col;
    if (now == last_tick) return stable;
    last_tick = now;
    cols = GPIO_ReadInputData(GPIOB);
    for (col = 0; col < 3; ++col) {
        if (cols & keypad_columns[col]) frame_key = frame_key ? '?' : keys[row][col];
    }
    if (row == 3) {
        if (frame_key == '?') frame_key = 0; /* Ignore chords across the whole scan. */
        if (frame_key != candidate) { candidate = frame_key; count = 1; }
        else if (count < 5) ++count;
        if (count == 5) stable = candidate;
        frame_key = 0;
    }
    gpio_mode(GPIOC, keypad_rows[row], GPIO_Mode_Out_OD);
    row = (row + 1) & 3;
    gpio_mode(GPIOC, keypad_rows[row], GPIO_Mode_Out_PP);
    return stable;
}

static void set_capture_edge(u16 polarity)
{
    TIM_ICInitTypeDef input;
    TIM_ICStructInit(&input);
    input.TIM_ICMode = TIM_ICMode_ICAP;
    input.TIM_Channel = channel;
    input.TIM_ICPolarity = polarity;
    input.TIM_ICSelection = TIM_ICSelection_DirectTI;
    TIM_ICInit(capture_timer, &input);
}

void echo_start(u8 sensor)
{
    const SensorPins *pins = &sensor_pins[sensor];
    u16 start;
    unsigned budget = 1024;
    capture_timer = pins->timer;
    channel = pins->channel;
    capture_it = (u16)(TIM_IT_CC1 << channel);
    overcapture_flag = (u16)(TIM_FLAG_CC1OF << channel);
    if (GPIO_ReadInputDataBit(pins->echo_port, pins->echo_pin)) { capture_state = PIN_HIGH; return; }
    capture_state = RISING;
    if (capture_timer == TIM4) {
        TIM_ClearFlag(TIM4, TIM_FLAG_CC1 | TIM_FLAG_CC2 | TIM_FLAG_CC1OF | TIM_FLAG_CC2OF);
    } else {
        set_capture_edge(TIM_ICPolarity_Rising);
        TIM_ClearFlag(capture_timer, capture_it | overcapture_flag);
        TIM_ITConfig(capture_timer, capture_it, ENABLE);
    }
    GPIO_SetBits(GPIOC, pins->trigger_pin);
    start = TIM_GetCounter(TIM2);
    /* Only the requested 10 us trigger uses a bounded foreground wait. */
    while ((u16)(TIM_GetCounter(TIM2) - start) < 10 && budget) --budget;
    GPIO_ResetBits(GPIOC, pins->trigger_pin);
    if (!budget) {
        TIM_ITConfig(capture_timer, capture_it, DISABLE);
        capture_state = TRIGGER_FAILED;
    }
}

void echo_interrupt(TIM_TypeDef *timer)
{
    u16 stamp;
    if (timer != capture_timer || TIM_GetITStatus(timer, capture_it) == RESET) return;
    switch (channel) {
        case 0: stamp = TIM_GetCapture1(timer); break;
        case 1: stamp = TIM_GetCapture2(timer); break;
        case 2: stamp = TIM_GetCapture3(timer); break;
        default: stamp = TIM_GetCapture4(timer); break;
    }
    /* Reading CCRx clears CCxIF in input-capture mode. CCxOF marks lost data. */
    if (TIM_GetFlagStatus(timer, overcapture_flag) == SET) {
        TIM_ClearFlag(timer, overcapture_flag);
        capture_state = OVERCAPTURE;
    } else if (capture_state == RISING) {
        rise = stamp;
        set_capture_edge(TIM_ICPolarity_Falling);
        capture_state = FALLING;
        return;
    } else if (capture_state == FALLING) {
        pulse = (u16)(stamp - rise);
        capture_state = COMPLETE;
    }
    TIM_ITConfig(timer, capture_it, DISABLE);
}

static void read_s5_capture(void)
{
    const u16 edges = TIM_FLAG_CC1 | TIM_FLAG_CC2;
    const u16 lost_edges = TIM_FLAG_CC1OF | TIM_FLAG_CC2OF;
    u16 flags = (u16)TIM4->SR;
    if (flags & lost_edges) {
        capture_state = OVERCAPTURE;
    } else if ((flags & edges) == edges) {
        u16 rising = TIM_GetCapture1(TIM4);
        u16 falling = TIM_GetCapture2(TIM4);
        pulse = (u16)(falling - rising);
        capture_state = (TIM4->SR & lost_edges) ? OVERCAPTURE : COMPLETE;
    } else if (flags & TIM_FLAG_CC1) {
        capture_state = FALLING;
    }
}

int echo_result(u32 elapsed_ms, int *distance)
{
    static const char *const diagnostic[] = {
        "NOT_SAMPLED", "NO_RISE", "NO_FALL", "INVALID_PULSE", "PIN_HIGH", "TRIGGER_FAILED", "OVERCAPTURE"
    };
    enum CaptureState state = capture_state;
    if (capture_timer == TIM4 && (state == RISING || state == FALLING)) {
        read_s5_capture();
        state = capture_state;
    }
    if ((state == RISING || state == FALLING) && elapsed_ms < ECHO_TIMEOUT_MS) return 0;
    TIM_ITConfig(capture_timer, capture_it, DISABLE);
    state = capture_state;
    *distance = -1;
    /* At the slot deadline even a short, late pulse (or wrapped CCR) is invalid.
       The channel IRQ is masked above; the next slot clears CCxIF/CCxOF. */
    if (elapsed_ms < ECHO_TIMEOUT_MS && state == COMPLETE &&
        pulse > 0 && pulse < ECHO_TIMEOUT_MS * 1000U) {
        *distance = (int)(((u32)pulse * 343 + 1000) / 2000);
        if (*distance == 0) *distance = -1;
    }
    last_echo = *distance >= 0 ? "OK" : diagnostic[state];
    capture_state = IDLE;
    return 1;
}

const char *echo_diagnostic(void)
{
    return last_echo;
}
