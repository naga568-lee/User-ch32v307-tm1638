#include "debug.h"

/* --- 1. TM1638 pins (GPIOA) --- */
#define TM_STB_H  GPIOA->BSHR = GPIO_Pin_5   // PA5 high
#define TM_STB_L  GPIOA->BCR  = GPIO_Pin_5   // PA5 low
#define TM_CLK_H  GPIOA->BSHR = GPIO_Pin_6   // PA6 high
#define TM_CLK_L  GPIOA->BCR  = GPIO_Pin_6   // PA6 low
#define TM_DIO_H  GPIOA->BSHR = GPIO_Pin_7   // PA7 high
#define TM_DIO_L  GPIOA->BCR  = GPIO_Pin_7   // PA7 low

/* --- 2. Segment codes 0~9 (custom wiring of this board) ---
 * Bit mapping derived from original 1~8 codes:
 *   a->bit1, b->bit0, c->bit6, d->bit4, e->bit3, f->bit2, g->bit7
 */
unsigned char num_codes[10] = {
    0x5f, // 0
    0x41, // 1
    0x9B, // 2
    0xD3, // 3
    0xC5, // 4
    0xD6, // 5
    0xDE, // 6
    0x43, // 7
    0xDF, // 8
    0xC7  // 9
};

/* --- 3. Shared with TIM3 ISR (ch32v30x_it.c) --- */
volatile unsigned int  g_count   = 0;   // 0 ~ 99999999
volatile unsigned char g_refresh = 1;   // 1 = display needs update

/* --- 4. Write / Read one byte, LSB first, ~240 kHz (conservative) --- */
static void TM1638_DIO_Input(void) {
    GPIO_InitTypeDef it = {0};
    it.GPIO_Pin  = GPIO_Pin_7;
    it.GPIO_Mode = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &it);
}

static void TM1638_DIO_Output(void) {
    GPIO_InitTypeDef it = {0};
    it.GPIO_Pin   = GPIO_Pin_7;
    it.GPIO_Mode  = GPIO_Mode_Out_PP;
    it.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &it);
}

void TM1638_Write_Byte(u8 dat) {
    for(u8 i = 0; i < 8; i++) {
        TM_CLK_L;
        if(dat & 0x01) TM_DIO_H;
        else TM_DIO_L;
        dat >>= 1;
        Delay_Us(2);            // was 1us; slower = safer margin
        TM_CLK_H;
        Delay_Us(2);
    }
}

u8 TM1638_Read_Byte(void) {
    u8 dat = 0;
    for(u8 i = 0; i < 8; i++) {
        TM_CLK_L;
        Delay_Us(2);
        TM_CLK_H;
        dat >>= 1;
        if(GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_7)) dat |= 0x80;
        Delay_Us(2);
    }
    return dat;
}

/* STB frame control.
 * At 96 MHz the gap between two adjacent STB instructions was only a few
 * tens of ns, which may be too short for TM1638 to latch a command.
 * Add 2us margin on every STB edge. */
static void TM1638_Begin(void) { TM_STB_L; Delay_Us(2); }
static void TM1638_End(void)   { TM_STB_H; Delay_Us(2); }

void TM1638_WriteCmd(u8 cmd) {
    TM1638_Begin();
    TM1638_Write_Byte(cmd);
    TM1638_End();
}

/* --- 5. GPIO init (no TM1638 command yet) --- */
void TM1638_GPIO_Init(void) {
    GPIO_InitTypeDef it = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    it.GPIO_Pin = GPIO_Pin_5 | GPIO_Pin_6 | GPIO_Pin_7;
    it.GPIO_Mode = GPIO_Mode_Out_PP;
    it.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &it);

    TM_STB_H;
    TM_CLK_H;
    TM_DIO_L;
}

/* --- 6. Diagnostic A: each pin takes a turn LOW (multimeter test) --- */
void Test_PinWalk(void) {
    printf("[A] pin walk: PA5/PA6/PA7 take turns LOW for 1s, others stay 3.3V\r\n");
    printf("    measure with multimeter (DC): expect 0V, 0V, 0V, then all 3.3V\r\n");
    for(int round = 1; round <= 2; round++) {
        TM_STB_L; TM_CLK_H; TM_DIO_H;
        printf("    round %d: PA5(STB)=0V   PA6=3.3V  PA7=3.3V\r\n", round);
        Delay_Ms(1000);
        TM_STB_H; TM_CLK_L; TM_DIO_H;
        printf("    round %d: PA5=3.3V  PA6(CLK)=0V   PA7=3.3V\r\n", round);
        Delay_Ms(1000);
        TM_STB_H; TM_CLK_H; TM_DIO_L;
        printf("    round %d: PA5=3.3V  PA6=3.3V  PA7(DIO)=0V\r\n", round);
        Delay_Ms(1000);
        TM_STB_H; TM_CLK_H; TM_DIO_H;
        printf("    round %d: all 3.3V\r\n", round);
        Delay_Ms(1000);
    }
}

/* --- 7. Diagnostic B: all segments + all LEDs blink --- */
void Test_AllDisplay(void) {
    printf("[B] display test: ALL ON 1.5s / ALL OFF 1.5s, 3 cycles\r\n");
    printf("    if wired correctly: all 8 digits show '8', all 8 LEDs light up\r\n");

    TM1638_WriteCmd(0x8F);           // display on, max brightness

    for(int n = 1; n <= 3; n++) {
        TM1638_WriteCmd(0x40);       // data write, auto-increment
        TM1638_Begin();
        TM1638_Write_Byte(0xC0);     // grid1 (leftmost)
        for(int i = 0; i < 16; i++) TM1638_Write_Byte(0xFF);
        TM1638_End();
        printf("    cycle %d: ALL ON\r\n", n);
        Delay_Ms(1500);

        TM1638_WriteCmd(0x40);
        TM1638_Begin();
        TM1638_Write_Byte(0xC0);
        for(int i = 0; i < 16; i++) TM1638_Write_Byte(0x00);
        TM1638_End();
        printf("    cycle %d: ALL OFF\r\n", n);
        Delay_Ms(1500);
    }
}

/* --- 8. Show a number on 8 digits (grid1 = rightmost), leading zeros blanked --- */
void TM1638_ShowNumber(unsigned int num) {
    u8 codes[8];

    for(u8 i = 0; i < 8; i++) {   // codes[0] = ones (rightmost), codes[7] = most significant (leftmost)
        if(num == 0 && i > 0) {
            codes[i] = 0x00;      // blank leading zeros
        } else {
            codes[i] = num_codes[num % 10];
            num /= 10;
        }
    }

    TM1638_WriteCmd(0x40);         // data write, auto-increment
    TM1638_Begin();
    TM1638_Write_Byte(0xC0);       // grid1 (rightmost), then 16 bytes (seg + LED per grid)
    for(int i = 0; i < 8; i++) {
        TM1638_Write_Byte(codes[i]);    // segments
        TM1638_Write_Byte(0x00);        // discrete LEDs off
    }
    TM1638_End();
}

/* --- 8b. Read all 4 key-scan bytes (all keys) --- */
u32 TM1638_ReadKeys(void) {
    u32 keys = 0;

    TM1638_Begin();
    TM1638_Write_Byte(0x42);       // read key scan data
    TM1638_DIO_Input();
    Delay_Us(2);
    for(u8 i = 0; i < 4; i++) {
        keys |= ((u32)TM1638_Read_Byte()) << (i * 8);
    }
    TM1638_DIO_Output();
    TM1638_End();

    return keys;
}

/* --- 9. TIM3: update interrupt every 0.8 s --- */
void TIM3_Init(void) {
    TIM_TimeBaseInitTypeDef tb = {0};
    NVIC_InitTypeDef nvic = {0};
    RCC_ClocksTypeDef clk;
    u32 timclk;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);

    // TIM3 clock = PCLK1, or PCLK1 x2 when APB1 prescaler != 1
    RCC_GetClocksFreq(&clk);
    timclk = clk.PCLK1_Frequency;
    if((RCC->CFGR0 & RCC_PPRE1) != RCC_PPRE1_DIV1) timclk *= 2;

    tb.TIM_Prescaler     = (u16)(timclk / 10000 - 1);  // counter clock = 10 kHz
    tb.TIM_Period        = 38000 - 1;                  // 38000 ticks = 3.8 s
    tb.TIM_CounterMode   = TIM_CounterMode_Up;
    tb.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(TIM3, &tb);

    TIM_ClearFlag(TIM3, TIM_FLAG_Update);
    TIM_ITConfig(TIM3, TIM_IT_Update, ENABLE);

    nvic.NVIC_IRQChannel = TIM3_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 1;
    nvic.NVIC_IRQChannelSubPriority = 1;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);

    TIM_Cmd(TIM3, ENABLE);
}

/* --- 10. Main: diagnostic sequence, then counter mode --- */
int main(void) {
    SystemCoreClockUpdate();
    Delay_Init();

    USART_Printf_Init(115200);
    printf("\r\n=== TM1638 diagnostic v2 ===\r\n");
    printf("[0] boot OK, SysClk = %u Hz, UART1 = PA9 @115200\r\n", SystemCoreClock);
    printf("    TM1638 wiring: STB=PA5, CLK=PA6, DIO=PA7\r\n");

    TM1638_GPIO_Init();
    Test_AllDisplay();
    TM1638_ShowNumber(g_count);   // show 0 at start

    printf("[C] entering counter mode: +1 every 3.8s\r\n");
    TIM3_Init();

    u32 prev_keys = 0;
    while(1) {
        u32 keys = TM1638_ReadKeys();
        if(keys != prev_keys) {
            prev_keys = keys;
            if(keys != 0) {
                u8 last_key = 0;
                printf("[K] raw=0x%08X, keys:", keys);
                for(u8 i = 0; i < 32; i++) {
                    if(keys & (1UL << i)) {
                        last_key = i + 1;
                        printf(" %u", last_key);
                    }
                }
                printf("\r\n");
                TM1638_ShowNumber(last_key);
            } else {
                TM1638_ShowNumber(g_count);
            }
        }
        if(g_refresh) {
            g_refresh = 0;
            if(keys == 0) {
                TM1638_ShowNumber(g_count);
            }
        }
        Delay_Ms(20);
    }
}
