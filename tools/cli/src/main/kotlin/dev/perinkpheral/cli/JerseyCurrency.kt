// SPDX-License-Identifier: MIT
package dev.perinkpheral.cli

/** Currency signs cut from each Jersey face's capitals, on its native pixel grid. */
class JerseyCurrency(private val render: (Int) -> FontFace.Glyph?) {
    private val h = latin('H')
    private val cap = h.height
    private val stem = h.rows[0].takeWhile { it }.size
    private val gap = maxOf(1, stem / 2)

    private fun latin(character: Char) = render(character.code)!!
    private fun canvas(width: Int, height: Int = cap) = List(height) { BooleanArray(width) }
    private fun copy(glyph: FontFace.Glyph) = glyph.rows.map { it.copyOf() }

    private fun fill(rows: List<BooleanArray>, x: Int, y: Int, width: Int, height: Int) {
        for (row in maxOf(0, y) until minOf(rows.size, y + height)) {
            for (column in maxOf(0, x) until minOf(rows[0].size, x + width)) rows[row][column] = true
        }
    }

    private fun blit(rows: List<BooleanArray>, source: List<BooleanArray>, x: Int = 0, y: Int = 0) {
        source.forEachIndexed { row, line ->
            line.forEachIndexed { column, ink ->
                if (ink) fill(rows, x + column, y + row, 1, 1)
            }
        }
    }

    private fun glyph(source: FontFace.Glyph, rows: List<BooleanArray>, top: Int = source.top): FontFace.Glyph {
        val width = rows[0].size
        val right = source.advance - source.left - source.width
        return FontFace.Glyph(width, rows.size, source.left, top, source.left + width + right, rows)
    }

    /** P with a bar across the stem under the bowl and the stem's foot under the bar. Room for
     * them is taken from the bowl's counter, which keeps at least two rows; the bar stands out
     * left of the stem by a stem and reaches half way under the bowl. */
    private fun ruble(): FontFace.Glyph {
        val p = latin('P')
        val bowlBottom = p.rows.indices.last { y -> p.rows[y].drop(stem).any { it } }
        val counter = p.rows.indices.filter { y ->
            val row = p.rows[y]
            row[0] && row.last { true } && (stem until p.width).any { !row[it] } &&
                (stem until p.width).any { row[it] }
        }
        val foot = stem
        val barTop = cap - foot - stem
        val lastBowlRow = barTop - gap - 1
        val cut = minOf(maxOf(0, bowlBottom - lastBowlRow), maxOf(0, counter.size - 2))
        val cutStart = if (counter.isEmpty()) 0 else counter[counter.size / 2] - cut / 2
        val bowl = (0..bowlBottom).filter { it < cutStart || it >= cutStart + cut }.map { p.rows[it] }
        val bar = bowl.size + gap
        val rows = canvas(p.width + stem, p.height)
        blit(rows, bowl, x = stem)
        fill(rows, stem, 0, stem, cap)
        fill(rows, 0, bar, 2 * stem + (p.width - stem) / 2, stem)
        return glyph(p, rows)
    }

    private fun bitcoin(): FontFace.Glyph {
        val b = latin('B')
        val tick = maxOf(1, stem / 2)
        val rows = canvas(b.width, cap + 2 * tick)
        blit(rows, b.rows, y = tick)
        for (x in listOf(stem - tick, 2 * stem + gap - tick)) {
            fill(rows, x, 0, tick, tick)
            fill(rows, x, tick + cap, tick, tick)
        }
        return glyph(b, rows, b.top + tick)
    }

    /** The O's corners and stems form a smaller ring, joined by four diagonal strokes. */
    private fun currency(): FontFace.Glyph {
        val o = latin('O')
        val width = maxOf(2 * stem + 3, o.width - 2)
        val height = cap - 2 * stem
        val ring = List(height) { y ->
            val sourceY = when {
                y < stem -> y
                y >= height - stem -> o.height - height + y
                else -> o.height / 2
            }
            BooleanArray(width) { x ->
                val sourceX = if (x < width / 2) x else o.width - width + x
                o.rows[sourceY][sourceX]
            }
        }
        val rows = canvas(width + 2 * stem)
        blit(rows, ring, x = stem, y = stem)
        for (step in 0..stem) {
            val farX = rows[0].size - stem - step
            val farY = cap - stem - step
            fill(rows, step, step, stem, stem)
            fill(rows, farX, step, stem, stem)
            fill(rows, step, farY, stem, stem)
            fill(rows, farX, farY, stem, stem)
        }
        return glyph(o, rows)
    }

    fun glyphs(): Map<Int, FontFace.Glyph> = mapOf(
        '₽'.code to ruble(),
        '₿'.code to bitcoin(),
        '¤'.code to currency(),
    )
}
