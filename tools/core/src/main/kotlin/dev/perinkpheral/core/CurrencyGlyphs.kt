// SPDX-License-Identifier: MIT
package dev.perinkpheral.core

/** Currency glyphs present in every firmware face and available in every language. */
object CurrencyGlyphs {
    const val CHARACTERS = "¢£¥€₽₿¤"
    val codePoints = CHARACTERS.codePoints().toArray().toSet()

    fun isCurrency(cp: Int): Boolean = cp in 0x20A0..0x20CF || cp == 0x24 || cp in 0xA2..0xA5 ||
        cp == 0x58F || cp == 0x60B || cp in 0x9F2..0x9F3 || cp == 0xAF1 || cp == 0xBF9 ||
        cp == 0xE3F || cp == 0x17DB || cp == 0xFDFC || cp == 0xFE69 || cp == 0xFF04 ||
        cp == 0xFFE0 || cp == 0xFFE1 || cp == 0xFFE5 || cp == 0xFFE6
}
