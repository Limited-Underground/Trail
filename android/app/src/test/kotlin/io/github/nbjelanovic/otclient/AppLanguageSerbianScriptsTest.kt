package io.github.nbjelanovic.otclient

import java.io.File
import javax.xml.parsers.DocumentBuilderFactory
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.w3c.dom.Element

/**
 * I-123 (D-196): Serbian is kept in two files, Latin (`values-b+sr+Latn`) and Cyrillic (`values-sr`), and the
 * Cyrillic text is the Latin text converted letter by letter. This fails when a Serbian string was changed in
 * one script only: every Cyrillic string must be exactly the conversion of its Latin string.
 */
class AppLanguageSerbianScriptsTest {
    private val res = File("src/main/res")

    /**
     * Words that stay in Latin letters in the Cyrillic file (product and technology names). A new one is added
     * here on purpose, with the string that needs it; anything else in Latin letters is a missed conversion.
     */
    private val keptInLatin = listOf("MeshTrail", "Bluetooth", "GPS", "QR")

    private val letters = mapOf(
        'a' to 'а', 'b' to 'б', 'v' to 'в', 'g' to 'г', 'd' to 'д', 'đ' to 'ђ', 'e' to 'е', 'ž' to 'ж', 'z' to 'з',
        'i' to 'и', 'j' to 'ј', 'k' to 'к', 'l' to 'л', 'm' to 'м', 'n' to 'н', 'o' to 'о', 'p' to 'п', 'r' to 'р',
        's' to 'с', 't' to 'т', 'ć' to 'ћ', 'u' to 'у', 'f' to 'ф', 'h' to 'х', 'c' to 'ц', 'č' to 'ч', 'š' to 'ш',
    )
    private val pairs = mapOf("lj" to 'љ', "nj" to 'њ', "dž" to 'џ')

    /** Left as written: the kept words, format arguments (`%1\$s`, `%d`) and escapes (`\n`, `\'`). */
    private val untouched = Regex(keptInLatin.joinToString("|") { Regex.escape(it) } + """|%(\d+\$)?[sd]|\\.""")

    private fun convertLetters(text: String): String {
        val out = StringBuilder()
        var i = 0
        while (i < text.length) {
            val pair = if (i + 1 < text.length) pairs[text.substring(i, i + 2).lowercase()] else null
            if (pair != null) {
                out.append(if (text[i].isUpperCase()) pair.uppercaseChar() else pair)
                i += 2
                continue
            }
            val letter = letters[text[i].lowercaseChar()]
            out.append(when {
                letter == null -> text[i]
                text[i].isUpperCase() -> letter.uppercaseChar()
                else -> letter
            })
            i++
        }
        return out.toString()
    }

    internal fun toCyrillic(latin: String): String {
        val out = StringBuilder()
        var from = 0
        for (match in untouched.findAll(latin)) {
            out.append(convertLetters(latin.substring(from, match.range.first))).append(match.value)
            from = match.range.last + 1
        }
        return out.append(convertLetters(latin.substring(from))).toString()
    }

    /** Every text in the file by a stable key: strings by name, plural and array items by name and place. */
    private fun texts(folder: String): Map<String, String> {
        val document = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(File(res, "$folder/strings.xml"))
        val found = LinkedHashMap<String, String>()
        val strings = document.getElementsByTagName("string")
        for (i in 0 until strings.length) {
            val element = strings.item(i) as Element
            found["string:${element.getAttribute("name")}"] = element.textContent
        }
        for (group in listOf("plurals", "string-array")) {
            val groups = document.getElementsByTagName(group)
            for (i in 0 until groups.length) {
                val element = groups.item(i) as Element
                val items = element.getElementsByTagName("item")
                for (j in 0 until items.length) {
                    val item = items.item(j) as Element
                    val place = item.getAttribute("quantity").ifEmpty { j.toString() }
                    found["$group:${element.getAttribute("name")}:$place"] = item.textContent
                }
            }
        }
        return found
    }

    @Test fun theConversionKnowsTheSerbianAlphabet() {
        assertEquals("Поруке", toCyrillic("Poruke"))
        assertEquals("Љубав, њива, џеп, ђак, ћуп, чаша, шума, жаба", toCyrillic("Ljubav, njiva, džep, đak, ćup, čaša, šuma, žaba"))
        assertEquals("ЊИВА ЏЕП", toCyrillic("NJIVA DŽEP"))
        assertEquals("MeshTrail преко Bluetooth-а, GPS сигнал", toCyrillic("MeshTrail preko Bluetooth-a, GPS signal"))
        assertEquals("Још %1\$s од %2\$d\\nНови ред \\'тако\\'", toCyrillic("Još %1\$s od %2\$d\\nNovi red \\'tako\\'"))
    }

    @Test fun everyCyrillicStringIsItsLatinStringConverted() {
        val latin = texts("values-b+sr+Latn")
        val cyrillic = texts("values-sr")
        assertEquals("The two Serbian files must hold the same strings", latin.keys, cyrillic.keys)
        assertTrue("The Serbian files hold no strings", latin.isNotEmpty())
        val problems = latin.mapNotNull { (key, text) ->
            val expected = toCyrillic(text)
            if (cyrillic[key] == expected) null
            else "$key\n  Latin:    $text\n  Cyrillic: ${cyrillic[key]}\n  expected: $expected"
        }
        assertTrue("Serbian Latin and Cyrillic are out of step (change both files; a word that stays in Latin " +
            "letters goes in keptInLatin):\n" + problems.joinToString("\n"), problems.isEmpty())
    }

    @Test fun aStringChangedInOneScriptOnlyIsCaught() {
        // The check itself: a Cyrillic text that no longer matches its Latin text is not accepted.
        assertEquals("Укључи Bluetooth", toCyrillic("Uključi Bluetooth"))
        assertTrue(toCyrillic("Isključi Bluetooth") != "Укључи Bluetooth")
        // Latin letters left in a Cyrillic text (a missed conversion) are not the conversion either.
        assertTrue(toCyrillic("Poruke") != "Poruke")
    }
}
