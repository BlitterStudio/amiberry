package com.blitterstudio.amiberry.overlay

import androidx.compose.foundation.layout.Column
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.res.stringResource
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.StorageMediaKind
import com.blitterstudio.amiberry.ui.components.MediaChooser

/**
 * The native dialogs the emulator asks for over whatever runs (the menu, a
 * running emulation): gui_message's message boxes and gui_ask_disk's
 * recovery requester (see src/osdep/android_overlay.cpp).
 */
@Composable
fun NativeDialogs(viewModel: OverlayViewModel) {
	viewModel.nativeMessages.firstOrNull()?.let { text ->
		AlertDialog(
			onDismissRequest = viewModel::dismissMessage,
			title = { Text(stringResource(R.string.overlay_message_title)) },
			text = { Text(text) },
			confirmButton = {
				TextButton(onClick = viewModel::dismissMessage) {
					Text(stringResource(R.string.overlay_message_ok))
				}
			}
		)
	}
	viewModel.recovery?.let { request -> FloppyRecoveryDialog(request, viewModel) }
}

/**
 * A drive's image was not found (a restored state, a moved file): locate a
 * replacement in the library or on the device, keep going without it, or
 * eject the disk.
 */
@Composable
private fun FloppyRecoveryDialog(request: FloppyRecoveryRequest, viewModel: OverlayViewModel) {
	if (viewModel.recoveryPicking) {
		val files by viewModel.floppies.collectAsState()
		MediaChooser(
			kind = StorageMediaKind.Floppy,
			files = files,
			onDismiss = viewModel::closeRecoveryPicker,
			onSelect = { viewModel.locateRecovery(request, it.path) }
		)
		return
	}
	AlertDialog(
		onDismissRequest = { viewModel.answerRecovery(OverlayNative.RECOVERY_SKIP) },
		title = { Text(stringResource(R.string.overlay_recovery_title, request.drive)) },
		text = {
			Text(
				stringResource(
					R.string.overlay_recovery_text,
					request.drive,
					request.missingPath.substringAfterLast('/')
				)
			)
		},
		confirmButton = {
			Button(onClick = viewModel::openRecoveryPicker) {
				Text(stringResource(R.string.overlay_recovery_locate))
			}
		},
		dismissButton = {
			Column(horizontalAlignment = Alignment.End) {
				TextButton(onClick = { viewModel.answerRecovery(OverlayNative.RECOVERY_SKIP) }) {
					Text(stringResource(R.string.overlay_recovery_skip))
				}
				TextButton(onClick = { viewModel.answerRecovery(OverlayNative.RECOVERY_EJECT) }) {
					Text(stringResource(R.string.overlay_recovery_eject))
				}
			}
		}
	)
}
