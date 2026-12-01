/* SPDX-License-Identifier: MIT */
/* The Unicode the JSON readers share: hex digits, surrogate pairs, UTF-8. */
#include <string.h>

#include "tinytest.h"
#include "unicode.h"

static void check_utf8(uint32_t code, const char *expected)
{
    char   out[UNICODE_UTF8_MAX];
    size_t length = unicode_utf8(code, out);
    CHECK(length == strlen(expected) && memcmp(out, expected, length) == 0);
}

int main(void)
{
    CHECK(unicode_hex_digit('0') == 0 && unicode_hex_digit('9') == 9);
    CHECK(unicode_hex_digit('a') == 10 && unicode_hex_digit('F') == 15);
    CHECK(unicode_hex_digit('g') == -1 && unicode_hex_digit('/') == -1);

    CHECK(unicode_is_high_surrogate(0xD800) && unicode_is_high_surrogate(0xDBFF));
    CHECK(!unicode_is_high_surrogate(0xDC00) && unicode_is_low_surrogate(0xDC00));
    CHECK(unicode_is_low_surrogate(0xDFFF) && !unicode_is_low_surrogate(0xE000));
    CHECK(unicode_join_surrogates(0xD83D, 0xDE00) == 0x1F600);

    check_utf8('A', "A");
    check_utf8(0xB0, "\xC2\xB0");
    check_utf8(0x416, "\xD0\x96");
    check_utf8(0x20AC, "\xE2\x82\xAC");
    check_utf8(0x1F600, "\xF0\x9F\x98\x80");
    REPORT();
}
