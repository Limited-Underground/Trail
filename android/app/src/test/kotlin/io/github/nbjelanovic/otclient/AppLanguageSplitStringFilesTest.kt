package io.github.nbjelanovic.otclient

import java.io.File
import javax.xml.parsers.DocumentBuilderFactory
import org.junit.Assert.assertTrue
import org.junit.Test
import org.w3c.dom.Comment
import org.w3c.dom.Element

/**
 * Visual Batch 2 (D-349): new strings go in their own files (`values/strings_<area>.xml`, for example
 * `strings_groups.xml`) so parallel work doesn't conflict in `strings.xml`. Each such file is kept in step the same
 * way as `strings.xml` (D-192, D-196): every language has the file with exactly the English strings, says whether it
 * was reviewed, and Serbian Cyrillic is its Latin converted letter by letter.
 */
class AppLanguageSplitStringFilesTest {
    private val res = File("src/main/res")
    private val serbian = AppLanguageSerbianScriptsTest()

    private fun folderFor(tag: String): String = when {
        tag == "en" -> "values"
        tag == "sr-Cyrl" -> "values-sr"
        tag.contains('-') -> "values-b+" + tag.replace('-', '+')
        else -> "values-$tag"
    }

    private val splitFiles: List<String> = File(res, "values").listFiles()!!
        .map { it.name }.filter { it.startsWith("strings_") && it.endsWith(".xml") }.sorted()

    private fun strings(file: File): Map<String, String> {
        val document = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file)
        val nodes = document.getElementsByTagName("string")
        return (0 until nodes.length).map { nodes.item(it) as Element }
            .filter { it.getAttribute("translatable") != "false" }
            .associate { it.getAttribute("name") to it.textContent }
    }

    @Test fun thereIsAtLeastTheGroupsFile() {
        assertTrue("values/strings_groups.xml is missing: $splitFiles", "strings_groups.xml" in splitFiles)
    }

    @Test fun everyLanguageHasEachSplitFileWithExactlyTheEnglishStrings() {
        val problems = splitFiles.flatMap { name ->
            val english = strings(File(res, "values/$name")).keys
            AppLanguage.entries.filter { it != AppLanguage.ENGLISH }.flatMap { language ->
                val file = File(res, "${folderFor(language.tag)}/$name")
                if (!file.isFile) return@flatMap listOf("${language.tag}: no $name")
                val translated = strings(file).keys
                (english - translated).map { "${language.tag}/$name: missing $it" } +
                    (translated - english).map { "${language.tag}/$name: not in English $it" }
            }
        }
        assertTrue("Split string files out of step:\n" + problems.joinToString("\n"), problems.isEmpty())
    }

    @Test fun everyTranslatedSplitFileSaysWhetherItWasReviewed() {
        val unmarked = splitFiles.flatMap { name ->
            AppLanguage.entries.filter { it != AppLanguage.ENGLISH }.mapNotNull { language ->
                val file = File(res, "${folderFor(language.tag)}/$name").takeIf { it.isFile } ?: return@mapNotNull null
                val document = DocumentBuilderFactory.newInstance().newDocumentBuilder().parse(file)
                val first = (0 until document.childNodes.length).map(document.childNodes::item)
                    .firstOrNull { it is Comment }?.textContent?.trim()?.substringBefore(':')
                "${language.tag}/$name".takeIf { first !in setOf("UNREVIEWED", "REVIEWED") }
            }
        }
        assertTrue("First comment must start UNREVIEWED: or REVIEWED: in $unmarked", unmarked.isEmpty())
    }

    @Test fun serbianCyrillicIsTheLatinConvertedLetterByLetter() {
        val problems = splitFiles.flatMap { name ->
            val latin = File(res, "values-b+sr+Latn/$name").takeIf { it.isFile }?.let(::strings) ?: return@flatMap emptyList()
            val cyrillic = File(res, "values-sr/$name").takeIf { it.isFile }?.let(::strings) ?: return@flatMap emptyList()
            latin.mapNotNull { (key, text) ->
                val expected = serbian.toCyrillic(text)
                "$name $key: expected \"$expected\", found \"${cyrillic[key]}\"".takeIf { cyrillic[key] != expected }
            }
        }
        assertTrue("Serbian scripts differ:\n" + problems.joinToString("\n"), problems.isEmpty())
    }
}
