package com.blitterstudio.amiberry

import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performTextInput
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
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		text(R.string.settings_setup_more_settings).performClick()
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
		text(R.string.settings_setup_storage_settings).performClick()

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

	@Test
	fun searchOpensFolderChooserAndBackKeepsTheQuery() {
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		text(R.string.settings_setup_more_settings).performClick()
		fun allSettings() = composeRule.onNodeWithTag("settings-page-6").performScrollTo().performClick()

		allSettings()
		text(R.string.settings_search_all_label).performTextInput("add directory")
		text(R.string.settings_storage_add_directory).assertIsDisplayed().performClick()
		text(R.string.media_choose_directory).assertIsDisplayed()
		text(R.string.media_browse_folders).assertIsDisplayed()
		text(R.string.media_browse_files).assertDoesNotExist()
		text(android.R.string.cancel).performClick()
		composeRule.onNodeWithContentDescription(composeRule.activity.getString(R.string.action_back)).performClick()

		allSettings()
		text(R.string.settings_storage_add_directory).assertIsDisplayed()
		text(R.string.settings_only_changed).performClick()
		text(R.string.settings_storage_add_directory).assertDoesNotExist()

		val back = composeRule.onNodeWithContentDescription(composeRule.activity.getString(R.string.action_back))
		back.performClick()
		back.performClick()
		waitForText("Amiga 500")
	}

	@Test
	fun newA500ShowsFloppyAndInputBeforeFullSettings() {
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		text(R.string.settings_storage_kickstart_rom_title).assertIsDisplayed()
		text(R.string.settings_storage_drive_df0).assertIsDisplayed()
		text(R.string.action_save).assertIsDisplayed()
		text(R.string.action_start).assertIsDisplayed()
		text(R.string.media_insert).performClick()
		text(R.string.media_choose_floppy).assertIsDisplayed()
		text(android.R.string.cancel).performClick()
		composeRule.onNodeWithTag("input-port1-dropdown").performScrollTo().assertIsDisplayed()

		text(R.string.settings_setup_more_settings).performScrollTo().performClick()
		composeRule.onNodeWithTag("settings-page-6").performScrollTo().assertIsDisplayed()
		text(R.string.settings_setup_title).performScrollTo().performClick()
		text(R.string.settings_storage_drive_df0).assertIsDisplayed()
	}

	@Test
	fun newCD32OpensCDChooserRatherThanFloppyChooser() {
		waitForText("CD32")
		composeRule.onNodeWithText("CD32").performClick()
		text(R.string.settings_storage_cd_image_title).assertIsDisplayed()
		text(R.string.settings_storage_drive_df0).assertDoesNotExist()
		text(R.string.media_insert).performClick()
		text(R.string.media_choose_cd).assertIsDisplayed()
		text(android.R.string.cancel).performClick()
	}

	private fun text(id: Int) = composeRule.onNodeWithText(composeRule.activity.getString(id))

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
