package com.blitterstudio.amiberry.ui.screens.settings

import androidx.annotation.StringRes
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.platform.LocalInputModeManager
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.model.MountKind

/** Editors and actions with no editable option row of their own in All Settings. */
internal enum class SettingsSearchLink(
	val page: SettingsPage,
	@param:StringRes val labelRes: Int,
	val mountKind: MountKind? = null,
	@param:StringRes val aliasRes: Int? = null
) {
	CustomControls(SettingsPage.Input, R.string.settings_input_custom_controls_title,
		aliasRes = R.string.settings_search_custom_controls_keywords),
	DiskSwapper(SettingsPage.Storage, R.string.settings_storage_diskswapper_title),
	AddHardfile(SettingsPage.Storage, R.string.settings_storage_add_hard_drive, MountKind.Hardfile),
	CreateHardfile(SettingsPage.Storage, R.string.media_create_blank_hardfile, MountKind.Hardfile),
	AddDirectory(SettingsPage.Storage, R.string.settings_storage_add_directory, MountKind.Directory,
		aliasRes = R.string.settings_search_directory_keywords),
	AddArchive(SettingsPage.Storage, R.string.settings_storage_add_archive, MountKind.Directory),
	AddTape(SettingsPage.Storage, R.string.settings_storage_add_tape_drive, MountKind.Tape)
}

/** Scroll to an actionable row, and give it focus when navigating with keys. */
@Composable
internal fun settingsSearchAnchor(jump: Boolean, onReached: () -> Unit): Modifier {
	if (!jump) return Modifier
	val bringIntoView = remember { BringIntoViewRequester() }
	val focus = remember { FocusRequester() }
	val inputMode = LocalInputModeManager.current
	LaunchedEffect(Unit) {
		withFrameNanos { }
		if (inputMode.inputMode == InputMode.Keyboard) focus.requestFocus()
		bringIntoView.bringIntoView()
		onReached()
	}
	return Modifier.bringIntoViewRequester(bringIntoView).focusRequester(focus)
}
