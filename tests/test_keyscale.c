#include <assert.h>
#include <stdint.h>
#include "../common/keyscale.h"

int main(void)
{
    /* Scale mask is relative to root; ties choose the lower in-scale note. */
    assert(sizeof(struct keyscale_cfg) == 16u);
    assert(keyscale_note(60u, 0, 0u, 0x0AB5u) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x05ADu) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x06ADu) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x05ABu) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x0AD5u) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x06B5u) == 60u);
    assert(keyscale_note(60u, 0, 0u, 0x0FFFu) == 60u);
    assert(keyscale_note(61u, 0, 0u, 0x0AB5u) == 60u);
    assert(keyscale_note(63u, 0, 2u, 0x0AB5u) == 62u);
    assert(keyscale_note(60u, 12, 0u, 0x0FFFu) == 72u);
    assert(keyscale_note(0u, -48, 0u, 0x0FFFu) == 0u);
    assert(keyscale_note(127u, 48, 0u, 0x0FFFu) == 127u);
    /* No source note means zero delta; source-note decoding is signed. */
    {
        int8_t delta = 0;
        assert(keyscale_note(60u, delta, 0u, 0x0FFFu) == 60u);
        delta = (int8_t)(60 - 60);
        assert(keyscale_note(60u, delta, 0u, 0x0FFFu) == 60u);
        delta = (int8_t)(48 - 60);
        assert(delta == -12);
        assert(keyscale_note(60u, delta, 0u, 0x0FFFu) == 48u);
        delta = (int8_t)(127 - 60);
        assert(delta == 67);
        assert(keyscale_note(60u, delta, 0u, 0x0FFFu) == 127u);
    }
    /* Signed shifts remain signed through the transposition arithmetic. */
    assert(keyscale_note(60u, -12, 0u, 0x0FFFu) == 48u);
    assert(keyscale_note(60u, 12, 0u, 0x0FFFu) == 72u);
    assert(keyscale_note(60u, -48, 0u, 0x0FFFu) == 12u);
    return 0;
}
