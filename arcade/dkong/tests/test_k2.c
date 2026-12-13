/* Report the shared self-test's return code on the K2 text plane. */
#include "test_arcade.c"

enum { K2_IO_PAGE = 1, K2_TEXT_PAGE = 2, K2_TEXT = 0xc000 };

void dk_k2_check(void)
{
    uint8_t result = dk_selftest();
    volatile uint8_t *text = (volatile uint8_t *)K2_TEXT;

    /* The loader starts with I/O mapped. Page 2 selects character RAM. */
    *(volatile uint8_t *)K2_IO_PAGE = K2_TEXT_PAGE;
    text[0] = 'D';
    text[1] = 'K';
    text[2] = ' ';
    text[3] = '0' + result / 10u;
    text[4] = '0' + result % 10u;
}
