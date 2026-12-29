package io.github.nbjelanovic.otclient

import java.io.File
import java.util.Locale

/**
 * The tests check the group delivery line in English as the app's own resource file has it
 * (res/values/strings_group_delivery.xml), with the English plural rule (1 is "one", anything else "other").
 */
internal object EnglishDeliveryWords : V1GroupDeliveryWords {
    private val xml by lazy { File("src/main/res/values/strings_group_delivery.xml").readText() }
    private fun unescape(value: String) = value.replace("\\'", "'").replace("\\\"", "\"").replace("&amp;", "&")
    private fun name(type: Class<*>, id: Int) = type.fields.single { it.getInt(null) == id }.name

    override fun text(id: Int): String {
        val name = name(R.string::class.java, id)
        return unescape(checkNotNull(Regex("<string name=\"$name\">(.*?)</string>").find(xml)) { name }.groupValues[1])
    }

    override fun plural(id: Int, count: Int, vararg args: Any): String {
        val name = name(R.plurals::class.java, id)
        val block = checkNotNull(Regex("<plurals name=\"$name\">(.*?)</plurals>", RegexOption.DOT_MATCHES_ALL).find(xml)) { name }
        val quantity = if (count == 1) "one" else "other"
        val item = checkNotNull(Regex("<item quantity=\"$quantity\">(.*?)</item>").find(block.groupValues[1])) { name }
        return String.format(Locale.ROOT, unescape(item.groupValues[1]), *args)
    }
}

/** The English delivery line, as a person reading the app in English sees it. */
internal fun V1GroupChatRules.deliveryText(message: V1GroupChatMessage): String = deliveryText(message, EnglishDeliveryWords)

/** A text the device already took, as the session records it. */
internal fun V1GroupChatStore.sent(groupId: ULong, text: String, delivery: io.github.nbjelanovic.otprotocol.CompanionGroupDelivery) {
    queue(groupId, text)
    check(sending(messages.last()))
    taken(delivery)
}
