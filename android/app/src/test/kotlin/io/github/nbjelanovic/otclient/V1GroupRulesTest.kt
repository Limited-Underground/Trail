package io.github.nbjelanovic.otclient

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

/** I-144 task 4: group names, member lines, the invitation countdown and where people are. */
class V1GroupRulesTest {
    @Test fun groupNamesFitTheInvitationLabel() {
        assertEquals("Ridge crew", V1GroupNameRules.clean("  Ridge crew "))
        assertNull(V1GroupNameRules.clean("   "))
        assertNull(V1GroupNameRules.clean("a".repeat(41)))
        assertEquals("a".repeat(40), V1GroupNameRules.clean("a".repeat(40)))
        // 40 characters, but more bytes than the device link carries.
        assertNull(V1GroupNameRules.clean("é".repeat(40)))
        assertTrue(V1GroupNameRules.tooLong("é".repeat(24)))
        assertEquals("é".repeat(23), V1GroupNameRules.clean("é".repeat(23)))
        assertEquals("ab", V1GroupNameRules.limit("a\nb"))
        assertEquals(40, V1GroupNameRules.limit("x".repeat(50)).length)
        // A surrogate pair is never cut in half.
        val emoji = "🏔"
        assertEquals(emoji.repeat(40), V1GroupNameRules.limit(emoji.repeat(41)))
        assertEquals("MeshTrail group", V1GroupNameRules.clean(V1GroupNameRules.FALLBACK))
    }

    @Test fun membersShowTheAdministratorAndThisPhone() {
        val admin = V1BoardGroupMember("Admin", administrator = true)
        val member = V1BoardGroupMember("Member 2", administrator = false)
        assertEquals("You · Administrator", groupMemberLine(admin, thisPhoneAdministers = true))
        // I-158: the administrator by the public name the device keeps in the roster.
        assertEquals("Admin · Administrator", groupMemberLine(admin, thisPhoneAdministers = false))
        assertEquals("Admin · Administrator", groupMemberLine(admin, thisPhoneAdministers = null))
        assertEquals("Administrator", groupMemberLine(V1BoardGroupMember("", administrator = true), null))
        assertEquals("Member 2", groupMemberLine(member, thisPhoneAdministers = true))
    }

    @Test fun invitationCountdown() {
        assertEquals("3:00 left", inviteTimeLeft(180_000))
        assertEquals("2:41 left", inviteTimeLeft(160_200))
        assertEquals("0:01 left", inviteTimeLeft(1))
        assertEquals("0:00 left", inviteTimeLeft(-5))
    }

    @Test fun joinTextFollowsTheLocationRule() {
        assertEquals(R.string.group_join_rule_off, joinRuleText(0))
        assertEquals(R.string.group_join_rule_preferred, joinRuleText(1))
        assertEquals(R.string.group_join_rule_required, joinRuleText(2))
        assertEquals(R.string.group_join_rule_unknown, joinRuleText(9))
    }

    @Test fun distanceAndDirectionFromThePhone() {
        val phone = V1PhonePosition(45.0, 19.0)
        fun at(lat: Double, lon: Double) =
            GroupLocationCoordinate.create((lat * 10_000_000).toInt(), (lon * 10_000_000).toInt())!!
        assertEquals("1.1 km north", V1GroupLocationRules.fromYou(phone, at(45.01, 19.0)))
        assertEquals("1.1 km south", V1GroupLocationRules.fromYou(phone, at(44.99, 19.0)))
        assertEquals("790 m east", V1GroupLocationRules.fromYou(phone, at(45.0, 19.01)))
        assertTrue(V1GroupLocationRules.fromYou(phone, at(45.005, 19.007)).endsWith("northeast"))
        assertTrue(V1GroupLocationRules.fromYou(phone, at(44.995, 18.993)).endsWith("southwest"))
        assertEquals("Within 20 m", V1GroupLocationRules.fromYou(phone, at(45.0001, 19.0)))
        assertEquals("11 km north", V1GroupLocationRules.fromYou(phone, at(45.1, 19.0)))
        assertEquals("10 m", V1GroupLocationRules.distanceText(4.0))
        assertEquals("north", V1GroupLocationRules.direction(359.0))
        assertEquals("northwest", V1GroupLocationRules.direction(315.0))
    }

    @Test fun ageIsPlain() {
        assertEquals("just now", V1GroupLocationRules.ageText(59))
        assertEquals("2 min ago", V1GroupLocationRules.ageText(120))
        assertEquals("3 h ago", V1GroupLocationRules.ageText(3 * 3_600 + 10))
        assertEquals("2 d ago", V1GroupLocationRules.ageText(2 * 86_400))
    }

    @Test fun lineNeverShowsCoordinates() {
        val position = GroupLocationPosition.available(
            GroupPositionState.STALE, GroupLocationCoordinate.create(451_234_567, 191_234_567)!!, 900, 12,
        )!!
        val withoutPhone = V1GroupLocationRules.line(position, null)
        assertEquals("Location received 15 min ago", withoutPhone)
        val withPhone = V1GroupLocationRules.line(position, V1PhonePosition(45.0, 19.0))
        assertTrue(withPhone.endsWith(" · 15 min ago"))
        listOf("45.12", "19.12", "latitude").forEach { assertFalse(withPhone.contains(it)) }
        assertEquals("Location not shared", V1GroupLocationRules.line(GroupLocationPosition.unavailable(), null))
    }
}
