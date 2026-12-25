package com.blitterstudio.amiberry

import android.view.KeyEvent
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsFocused
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performImeAction
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTextInput
import androidx.lifecycle.ViewModelProvider
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.blitterstudio.amiberry.data.ContentFolders
import com.blitterstudio.amiberry.data.FileRepository
import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.ui.MainActivity
import com.blitterstudio.amiberry.ui.isTvDevice
import com.blitterstudio.amiberry.ui.viewmodel.SettingsViewModel
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.io.RandomAccessFile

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
		showAdvancedOptions()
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
	fun tvDirectorySearchOpensWithDpadAndBackReturnsToStorage() {
		assumeTrue(isTvDevice(composeRule.activity))
		val instrumentation = InstrumentationRegistry.getInstrumentation()
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		showAdvancedOptions()
		composeRule.onNodeWithTag("settings-page-6").performScrollTo().performClick()

		val search = text(R.string.settings_search_all_label)
		search.performSemanticsAction(SemanticsActions.RequestFocus)
		instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_CENTER)
		search.performTextInput("dir")
		search.performImeAction()
		val result = text(R.string.settings_storage_add_directory)
		result.performSemanticsAction(SemanticsActions.RequestFocus)
		result.assertIsFocused()
		instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_CENTER)

		text(R.string.media_choose_directory).assertIsDisplayed()
		text(R.string.media_browse_folders).assertIsFocused()
		text(R.string.media_browse_files).assertDoesNotExist()
		instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_BACK)
		text(R.string.media_choose_directory).assertDoesNotExist()
		text(R.string.storage_editor_add_other_drive).assertIsFocused()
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
		composeRule.onNodeWithTag("settings-page-6").assertDoesNotExist()
		showAdvancedOptions()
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

	@Test
	fun floppyOnlyDraftCanBeResumedAndClearsWhenEjected() {
		val context = composeRule.activity
		val folder = ContentFolders.categoryDir(context, FileCategory.FLOPPIES)
		folder.mkdirs()
		val disk = File.createTempFile("draft-recovery-", ".adf", folder)
		try {
			RandomAccessFile(disk, "rw").use { it.setLength(901_120) }
			runBlocking { FileRepository.getInstance(context).rescanCategory(FileCategory.FLOPPIES) }

			openNewA500()
			text(R.string.media_insert).performClick()
			composeRule.onNodeWithText(disk.name).performClick()
			backToLibrary()
			text(R.string.library_continue_editing_draft).assertIsDisplayed().performClick()
			composeRule.onNodeWithText(disk.name).assertIsDisplayed()

			text(R.string.media_eject).performClick()
			backToLibrary()
			text(R.string.library_continue_editing_draft).assertDoesNotExist()
		} finally {
			disk.delete()
			runBlocking { FileRepository.getInstance(context).rescanCategory(FileCategory.FLOPPIES) }
		}
	}

	@Test
	fun inputOnlyDraftIsProtectedWhenChoosingAnotherModel() {
		openNewA500()
		val editor = ViewModelProvider(composeRule.activity)[SettingsViewModel::class.java]
		val initialDevice = composeRule.runOnIdle { editor.settings.joyport1 }
		val newDevice = if (initialDevice == "joy1") "joy0" else "joy1"
		val port = composeRule.onNodeWithTag("input-port1-dropdown")
		fun selectDevice(device: String) {
			port.performScrollTo().performClick()
			composeRule.onNodeWithTag("input-port1-option-$device").performClick()
		}
		selectDevice(newDevice)
		backToLibrary()
		text(R.string.library_continue_editing_draft).assertIsDisplayed()
		composeRule.onNodeWithText("Amiga 1200").performClick()
		text(R.string.dialog_unsaved_new_config_message).assertIsDisplayed()
		text(R.string.action_continue_editing).performClick()
		text(R.string.settings_setup_title).assertIsDisplayed()
		composeRule.runOnIdle { assertEquals(newDevice, editor.settings.joyport1) }

		selectDevice(initialDevice)
		backToLibrary()
		text(R.string.library_continue_editing_draft).assertDoesNotExist()
	}

	@Test
	fun tvDpadUpReachesDraftCardAndOkResumesEditing() {
		assumeTrue(isTvDevice(composeRule.activity))
		val instrumentation = InstrumentationRegistry.getInstrumentation()
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		val editor = ViewModelProvider(composeRule.activity)[SettingsViewModel::class.java]
		val initialDevice = composeRule.runOnIdle { editor.settings.joyport1 }
		val newDevice = if (initialDevice == "joy1") "joy0" else "joy1"
		val port = composeRule.onNodeWithTag("input-port1-dropdown")
		port.performScrollTo().performClick()
		composeRule.onNodeWithTag("input-port1-option-$newDevice").performClick()
		composeRule.runOnIdle { assertEquals(newDevice, editor.settings.joyport1) }
		composeRule.onNodeWithContentDescription(composeRule.activity.getString(R.string.action_back)).performClick()

		val draftLabel = composeRule.activity.getString(R.string.library_continue_editing_draft)
		waitForText(draftLabel)
		val draft = composeRule.onNodeWithText(draftLabel)
		val importRoms = text(R.string.action_import_roms)
		importRoms.performSemanticsAction(SemanticsActions.RequestFocus)
		importRoms.assertIsFocused()
		instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_UP)
		draft.assertIsFocused()
		instrumentation.sendKeyDownUpSync(KeyEvent.KEYCODE_DPAD_CENTER)
		waitForText(composeRule.activity.getString(R.string.settings_storage_drive_df0))
		port.performScrollTo().assertIsDisplayed()
		composeRule.runOnIdle { assertEquals(newDevice, editor.settings.joyport1) }
	}

	private fun openNewA500() {
		waitForText("Amiga 500")
		composeRule.onNodeWithText("Amiga 500").performClick()
		text(R.string.settings_setup_title).assertIsDisplayed()
	}

	private fun backToLibrary() {
		val back = composeRule.onNodeWithContentDescription(composeRule.activity.getString(R.string.action_back))
		back.performClick()
		back.performClick()
	}

	private fun showAdvancedOptions() {
		val settings = ViewModelProvider(composeRule.activity)[SettingsViewModel::class.java]
		composeRule.runOnUiThread { settings.setShowAdvanced(true) }
		composeRule.waitForIdle()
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
