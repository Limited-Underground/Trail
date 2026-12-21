package io.github.nbjelanovic.otclient

import java.io.File
import javax.xml.parsers.DocumentBuilderFactory
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.w3c.dom.Comment
import org.w3c.dom.Element

/**
 * Visual Batch 2 (D-349): Chat options' words live in their own file, strings_chat_options.xml, so parallel screen
 * work does not touch the shared strings.xml. As [AppLanguageResourcesTest] does for strings.xml (D-192): every
 * language has the file, with exactly the English names, none empty, and says whether it was reviewed.
 */
class ChatOptionsStringsTest {
    private val res = File("src/main/res")
    private val folders = res.listFiles()!!.filter { File(it, "strings.xml").isFile }

    private fun strings(folder: File): Map<String, String> {
        val document = DocumentBuilderFactory.newInstance().newDocumentBuilder()
            .parse(File(folder, "strings_chat_options.xml"))
        val strings = document.getElementsByTagName("string").let { nodes ->
            (0 until nodes.length).map { nodes.item(it) as Element }.associate { it.getAttribute("name") to it.textContent }
        }
        // A string-array counts as one entry per item (D-350's compass points and directions): same count everywhere.
        val arrays = document.getElementsByTagName("string-array").let { nodes ->
            (0 until nodes.length).map { nodes.item(it) as Element }.flatMap { array ->
                val items = array.getElementsByTagName("item")
                (0 until items.length).map { "${array.getAttribute("name")}[$it]" to items.item(it).textContent }
            }
        }
        return strings + arrays
    }

    @Test fun everyLanguageHasExactlyTheEnglishChatOptionsStrings() {
        assertEquals(10, folders.size)
        val english = strings(File(res, "values")).keys
        assertTrue(english.isNotEmpty())
        folders.forEach { folder ->
            val translated = strings(folder)
            assertEquals("${folder.name}: names", english, translated.keys)
            assertTrue("${folder.name}: an empty string", translated.values.none { it.isBlank() })
        }
    }

    @Test fun everyTranslationSaysWhetherItWasReviewed() {
        folders.filter { it.name != "values" }.forEach { folder ->
            val document = DocumentBuilderFactory.newInstance().newDocumentBuilder()
                .parse(File(folder, "strings_chat_options.xml"))
            val first = (0 until document.childNodes.length).map(document.childNodes::item).firstOrNull { it is Comment }
            val marker = first?.textContent?.trim()?.substringBefore(':')
            assertTrue("${folder.name}: first comment must start UNREVIEWED: or REVIEWED:",
                marker in setOf("UNREVIEWED", "REVIEWED"))
        }
    }
}
