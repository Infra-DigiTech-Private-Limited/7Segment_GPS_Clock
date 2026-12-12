/*
 * WorldClock 6-digit 7-segment display - ATmega8 @ 8 MHz
 * C source rebuilt from WorldClock_Display_m8_8MHz.hex (same behaviour).
 *
 * Hardware (confirmed: digit active HIGH, segment active HIGH)
 *   Segments a..f = PB0..PB5, g = PC4, dp = PD3
 *   Digits 1..4   = PC0..PC3, digit 5 = PD5, digit 6 = PC5
 *   UART RX       = PD0, 9600 baud 8N1
 *   PD2, PD4      = held LOW (RS-485 DE / RE = receive mode)
 *
 * Serial frame (11 bytes):   { 1 c c c c c c c c }
 *   '{'  start, '1' = display address, 8 chars '0'-'9' or '?', '}' end
 *   First 6 chars are shown as HH.MM.SS ('?' = blank digit).
 *   No valid frame for 10 s -> display shows "------".
 *
 * Fuses (8 MHz internal RC): lfuse = 0xE4, hfuse = 0xD9
 */
#define F_CPU 8000000UL
#include <avr/io.h>
#include <avr/interrupt.h>
#include <util/delay.h>

/* ---------------- user settings ---------------- */
#define BAUD            9600UL
#define DISPLAY_ADDR    '1'      /* address byte expected after '{'          */
#define TIMEOUT_MS      60000UL  /* show "------" only if no valid frame for 60 s (was 10 s) */
#define DP_MASK         0x00     /* decimal points OFF (was 0x0A = after digit 2 and 4) */
#define NUM_DIGITS      6
#define PAYLOAD_LEN     8        /* characters between address and '}'       */
/* ----------------------------------------------- */

typedef struct {
    volatile uint8_t *port;
    volatile uint8_t *ddr;
    uint8_t mask;
} pin_t;

/* Digit select lines, digit 1 .. 6 (active HIGH) */
static const pin_t digitPins[NUM_DIGITS] = {
    { &PORTC, &DDRC, 1<<PC0 },
    { &PORTC, &DDRC, 1<<PC1 },
    { &PORTC, &DDRC, 1<<PC2 },
    { &PORTC, &DDRC, 1<<PC3 },
    { &PORTD, &DDRD, 1<<PD5 },
    { &PORTC, &DDRC, 1<<PC5 },
};

/* Segment lines a,b,c,d,e,f,g,dp (active HIGH) */
static const pin_t segPins[8] = {
    { &PORTB, &DDRB, 1<<PB0 },  /* a  */
    { &PORTB, &DDRB, 1<<PB1 },  /* b  */
    { &PORTB, &DDRB, 1<<PB2 },  /* c  */
    { &PORTB, &DDRB, 1<<PB3 },  /* d  */
    { &PORTB, &DDRB, 1<<PB4 },  /* e  */
    { &PORTB, &DDRB, 1<<PB5 },  /* f  */
    { &PORTC, &DDRC, 1<<PC4 },  /* g  */
    { &PORTD, &DDRD, 1<<PD3 },  /* dp */
};

static const uint8_t seg7[10] = {0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};

static char timeText[PAYLOAD_LEN] = {'-','-','-','-','-','-',' ',' '};
static const char noDataText[NUM_DIGITS] = {'-','-','-','-','-','-'};

static volatile uint8_t  segBuf[NUM_DIGITS];   /* segment pattern per digit */
static volatile uint8_t  curDigit = 0;
static volatile uint32_t msTicks  = 0;

static uint8_t  rxBuf[PAYLOAD_LEN + 2];        /* addr + payload + '}' */
static int8_t   rxIdx = -1;                    /* -1 = waiting for '{' */
static uint8_t  haveData = 0;
static uint32_t lastFrameMs = 0;

/* ---------------- display ---------------- */
static void allDigitsOff(void)
{
    for (uint8_t i = 0; i < NUM_DIGITS; i++) *digitPins[i].port &= ~digitPins[i].mask;
}

static void allSegmentsOff(void)
{
    for (uint8_t i = 0; i < 8; i++) *segPins[i].port &= ~segPins[i].mask;
}

static uint8_t charToSeg(char c)
{
    if (c >= '0' && c <= '9') return seg7[c - '0'];
    if (c == '-') return 0x40;       /* middle segment */
    return 0x00;                     /* '?', space, others = blank */
}

static void showText(const char *s, uint8_t dpMask)
{
    for (uint8_t i = 0; i < NUM_DIGITS; i++) {
        uint8_t p = charToSeg(s[i]);
        if (dpMask & (1 << i)) p |= 0x80;
        segBuf[i] = p;
    }
}

static void refreshDisplay(void)
{
    if (haveData) showText(timeText, DP_MASK);
    else          showText(noDataText, 0);
}

/* 1 ms multiplex interrupt */
ISR(TIMER2_COMP_vect)
{
    msTicks++;

    allDigitsOff();
    allSegmentsOff();
    _delay_us(40);                   /* blanking - prevents ghosting */

    if (++curDigit >= NUM_DIGITS) curDigit = 0;

    uint8_t p = segBuf[curDigit];
    for (uint8_t s = 0; s < 8; s++) {
        if (p & (1 << s)) *segPins[s].port |=  segPins[s].mask;
        else              *segPins[s].port &= ~segPins[s].mask;
    }
    *digitPins[curDigit].port |= digitPins[curDigit].mask;
}

static uint32_t millis(void)
{
    uint8_t sreg = SREG;
    cli();
    uint32_t t = msTicks;
    SREG = sreg;
    return t;
}

/* ---------------- init ---------------- */
static void init(void)
{
    for (uint8_t i = 0; i < 8; i++)          *segPins[i].ddr   |= segPins[i].mask;
    for (uint8_t i = 0; i < NUM_DIGITS; i++) *digitPins[i].ddr |= digitPins[i].mask;
    allSegmentsOff();
    allDigitsOff();

    /* RS-485 transceiver: DE/RE low = receive */
    DDRD  |=  (1<<PD2) | (1<<PD4);
    PORTD &= ~((1<<PD2) | (1<<PD4));

    /* UART 9600 8N1, receive only */
    UBRRH = 0;
    UBRRL = (uint8_t)(F_CPU / (16UL * BAUD) - 1);   /* 51 */
    UCSRA = 0;
    UCSRB = (1<<RXEN);
    UCSRC = (1<<URSEL) | (1<<UCSZ1) | (1<<UCSZ0);

    refreshDisplay();

    /* Timer2 CTC, /64, OCR2=124 -> 1 ms */
    TCCR2 = (1<<WGM21) | (1<<CS22);
    OCR2  = 124;
    TCNT2 = 0;
    TIMSK |= (1<<OCIE2);
    sei();
}

/* ---------------- serial frame ---------------- */
static void processFrame(void)
{
    if (rxBuf[0] != DISPLAY_ADDR)          return;
    if (rxBuf[PAYLOAD_LEN + 1] != '}')     return;

    for (uint8_t i = 1; i <= PAYLOAD_LEN; i++) {
        char c = rxBuf[i];
        if (!((c >= '0' && c <= '9') || c == '?')) return;
    }

    for (uint8_t i = 0; i < PAYLOAD_LEN; i++) timeText[i] = rxBuf[i + 1];

    haveData    = 1;
    lastFrameMs = millis();
    refreshDisplay();
}

static void pollUart(void)
{
    while (UCSRA & (1<<RXC)) {
        uint8_t c = UDR;

        if (c == '{') { rxIdx = 0; continue; }
        if (rxIdx < 0) continue;

        rxBuf[rxIdx++] = c;
        if (rxIdx >= (int8_t)sizeof(rxBuf)) {
            processFrame();
            rxIdx = -1;
        }
    }
}

static void checkTimeout(void)
{
    if (haveData && (millis() - lastFrameMs) > TIMEOUT_MS) {
        haveData = 0;
        refreshDisplay();
    }
}

int main(void)
{
    init();
    for (;;) {
        pollUart();
        checkTimeout();
    }
}
