package com.blitterstudio.amiberry

import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.blitterstudio.amiberry.ui.MainActivity
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class AndroidAppSmokeTest {

	@get:Rule
	val composeRule = createAndroidComposeRule<MainActivity>()

	@Test
	fun launcherShellShowsStableTopLevelLabels() {
		waitForText("Quick Start")

		composeRule.onNodeWithText("Quick Start").assertIsDisplayed()
		composeRule.onNodeWithText("Settings").assertIsDisplayed()
		composeRule.onNodeWithText("Files").assertIsDisplayed()
		composeRule.onNodeWithText("Configs").assertIsDisplayed()
	}

	@Test
	fun onScreenJoystickCanOnlyBeAssignedToJoystickPort() {
		waitForText("Quick Start")

		composeRule.onNodeWithText("Settings").performClick()
		// The phone's editor lists its pages; Input is the fourth.
		composeRule.onNodeWithTag("settings-page-3").performScrollTo().performClick()

		composeRule.onNodeWithTag("input-port0-dropdown").performClick()
		assertTagIsNotDisplayed("input-port0-option-onscreen_joy")
		composeRule.onNodeWithTag("input-port0-option-mouse").performClick()

		composeRule.onNodeWithTag("input-port1-dropdown").performClick()
		composeRule.onNodeWithTag("input-port1-option-onscreen_joy").assertIsDisplayed()
	}

	@Test
	fun cancellingEitherAddHardfileFlowDoesNotLeaveAMount() {
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		composeRule.onNodeWithTag("settings-page-4").performScrollTo().performClick()

		fun text(id: Int) = composeRule.onNodeWithText(composeRule.activity.getString(id))
		fun countMounts() = composeRule.onAllNodesWithContentDescription(
			composeRule.activity.getString(R.string.settings_storage_remove_hard_drive)
		).fetchSemanticsNodes().size

		val before = countMounts()
		val add = text(R.string.settings_storage_add_hard_drive)
		add.assertIsDisplayed().performClick()
		text(R.string.media_browse_files).assertIsDisplayed()
		text(android.R.string.cancel).performClick()
		assertEquals(before, countMounts())

		add.performClick()
		text(R.string.media_create_blank_hardfile).performClick()
		text(R.string.settings_storage_create_hardfile).assertIsDisplayed()
		text(R.string.action_cancel).performClick()
		assertEquals(before, countMounts())
	}

	private fun waitForText(text: String) {
		composeRule.waitUntil(timeoutMillis = 10_000) {
			isTextDisplayed(text)
		}
	}

	private fun isTextDisplayed(text: String): Boolean =
		try {
			composeRule.onNodeWithText(text).assertIsDisplayed()
			true
		} catch (_: AssertionError) {
			false
		}

	private fun assertTagIsNotDisplayed(tag: String) {
		if (isTagDisplayed(tag)) {
			throw AssertionError("Found unexpected visible node with tag $tag")
		}
	}

	private fun isTagDisplayed(tag: String): Boolean =
		try {
			composeRule.onNodeWithTag(tag).assertIsDisplayed()
			true
		} catch (_: AssertionError) {
			false
		}
}
