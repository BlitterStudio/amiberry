package com.blitterstudio.amiberry.ui.components

import android.view.KeyEvent as AndroidKeyEvent
import androidx.annotation.StringRes
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.FileManager
import com.blitterstudio.amiberry.data.FileRepository
import com.blitterstudio.amiberry.data.ImportFeedback
import com.blitterstudio.amiberry.data.MediaSelection
import com.blitterstudio.amiberry.data.SharedMedia
import com.blitterstudio.amiberry.data.StorageMediaKind
import com.blitterstudio.amiberry.data.model.AmigaFile
import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.ui.dpadFocusIndicator
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

@Composable
internal fun MediaSlot(
	label: String,
	kind: StorageMediaKind,
	files: List<AmigaFile>,
	path: String,
	onSelect: (MediaSelection) -> Unit,
	onEject: (() -> Unit)? = null,
	modifier: Modifier = Modifier
) {
	val context = LocalContext.current
	var choosing by rememberSaveable { mutableStateOf(false) }
	var available by remember(path) { mutableStateOf(true) }
	val chooseFocus = remember { FocusRequester() }
	var ejectFocused by remember { mutableStateOf(false) }
	LaunchedEffect(path) {
		if (path.isNotEmpty()) available = withContext(Dispatchers.IO) { SharedMedia.isAvailable(context, path) }
	}
	Column {
		Text(label, style = MaterialTheme.typography.labelMedium)
		if (path.isNotEmpty()) {
			Text(SharedMedia.displayName(path), maxLines = 2, overflow = TextOverflow.Ellipsis)
			if (!available) Text(stringResource(R.string.media_unavailable), color = MaterialTheme.colorScheme.error)
		}
		Row(verticalAlignment = Alignment.CenterVertically) {
			MediaButton(
				when {
					path.isEmpty() -> R.string.media_insert
					available -> if (kind.allowsFolder) R.string.media_change_source else R.string.media_change_file
					kind.allowsFolder -> R.string.media_locate_source
					else -> R.string.media_locate_file
				},
				onClick = { choosing = true }, modifier = modifier.focusRequester(chooseFocus)
			)
			if (path.isNotEmpty() && onEject != null) {
				MediaButton(R.string.media_eject, onClick = {
					if (ejectFocused) chooseFocus.requestFocus()
					onEject()
				}, modifier = Modifier.onFocusChanged { ejectFocused = it.isFocused })
			}
		}
	}
	if (choosing) MediaChooser(kind, files, onDismiss = { choosing = false }, onSelect = {
		choosing = false
		available = true
		onSelect(it)
	})
}

@Composable
internal fun MediaChooser(
	kind: StorageMediaKind,
	files: List<AmigaFile>,
	onDismiss: () -> Unit,
	onSelect: (MediaSelection) -> Unit,
	onCreate: (() -> Unit)? = null
) {
	val context = LocalContext.current
	val scope = rememberCoroutineScope()
	var busy by remember { mutableStateOf(false) }
	var pending by remember { mutableStateOf<SharedMedia.Pick?>(null) }
	val archives by produceState(emptyList<AmigaFile>(), kind) {
		if (kind == StorageMediaKind.DirectoryOrArchive || kind == StorageMediaKind.Archive || kind == StorageMediaKind.Tape) {
			value = withContext(Dispatchers.IO) {
				FileManager.scanDirectory(FileManager.getCategoryDir(context, FileCategory.HARD_DRIVES), kind.extensions, FileCategory.HARD_DRIVES)
			}
		}
	}
	val choices = remember(files, archives, kind) {
		if (kind == StorageMediaKind.Directory) emptyList()
		else (files + archives).distinctBy { it.path }.filter { kind.acceptsFile(it.name) }
	}

	suspend fun attach(original: SharedMedia.Pick.Original) {
		val remembered = withContext(Dispatchers.IO) { SharedMedia.rememberAccess(context, original) }
		if (remembered) {
			onSelect(original.media)
		} else if (original.uri != null) {
			pending = if (original.media.readOnly) SharedMedia.Pick.Copy(original.uri)
			else original.copy(media = original.media.copy(readOnly = true), needsReadOnlyChoice = true)
		}
	}

	fun process(block: suspend () -> SharedMedia.Pick) {
		if (busy) return
		busy = true
		pending = null
		scope.launch {
			try {
				val result = withContext(Dispatchers.IO) { block() }
				if (result is SharedMedia.Pick.Original && !result.needsReadOnlyChoice) attach(result) else pending = result
			} catch (cancelled: CancellationException) {
				throw cancelled
			} catch (_: Exception) {
				pending = SharedMedia.Pick.Unavailable
			} finally {
				busy = false
			}
		}
	}

	val picker = rememberImportPicker(
		mimeTypes = arrayOf("*/*"),
		extensions = kind.extensions,
		acceptsFileName = kind::acceptsFile,
		onFolder = if (kind.allowsFolder) ({ folder: PickedFolder ->
			if (folder is PickedFolder.Local) process { SharedMedia.localPick(kind, folder.dir) }
		}) else null,
		folderLabelRes = R.string.media_use_folder
	) { uris -> uris.firstOrNull()?.let { uri -> process { SharedMedia.pick(context, kind, uri) } } }

	val prompt = pending
	AlertDialog(
		onDismissRequest = { if (!busy) { if (prompt == null) onDismiss() else pending = null } },
		modifier = Modifier.onPreviewKeyEvent {
			val event = it.nativeKeyEvent
			if (event.keyCode != AndroidKeyEvent.KEYCODE_BUTTON_B) false else {
				if (event.action == AndroidKeyEvent.ACTION_UP && !busy) {
					if (prompt == null) onDismiss() else pending = null
				}
				true
			}
		},
		title = { Text(stringResource(kind.titleRes)) },
		text = {
			when (prompt) {
				is SharedMedia.Pick.Original -> Text(stringResource(R.string.media_read_only_message))
				is SharedMedia.Pick.Copy -> Text(stringResource(R.string.media_copy_message))
				SharedMedia.Pick.NeedsDeviceFolder -> Text(stringResource(R.string.media_needs_companion_folder))
				is SharedMedia.Pick.MissingCompanion -> Text(stringResource(R.string.media_missing_companion, prompt.name))
				is SharedMedia.Pick.NoSpace -> Text(stringResource(prompt.feedback.stringRes, *prompt.feedback.args))
				SharedMedia.Pick.Unsupported -> Text(stringResource(R.string.media_wrong_type))
				SharedMedia.Pick.Unavailable -> Text(stringResource(R.string.media_unavailable))
				null -> Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
					if (busy) CircularProgressIndicator()
					if (kind != StorageMediaKind.Directory) {
						MediaButton(R.string.media_browse_files, picker::pickFiles, enabled = !busy, initialFocus = true)
					}
					if (kind.allowsFolder) {
						MediaButton(R.string.media_browse_folders, picker::browseFolders, enabled = !busy,
							initialFocus = kind == StorageMediaKind.Directory)
					}
					if (onCreate != null) MediaButton(R.string.media_create_blank_hardfile, onCreate, enabled = !busy)
					if (choices.isNotEmpty()) {
						Text(stringResource(R.string.media_from_library), style = MaterialTheme.typography.titleSmall)
						LazyColumn(modifier = Modifier.heightIn(max = 240.dp)) {
							items(choices, key = { it.path }) { file ->
								val choose = { process { SharedMedia.localPick(kind, File(file.path)) } }
								TextButton(onClick = choose, enabled = !busy, modifier = Modifier.fillMaxWidth().mediaGamepadClick(choose).dpadFocusIndicator()) {
									Text(file.name, modifier = Modifier.fillMaxWidth(), maxLines = 2, overflow = TextOverflow.Ellipsis)
								}
							}
						}
					}
				}
			}
		},
		confirmButton = {
			when (prompt) {
				is SharedMedia.Pick.Original -> MediaButton(R.string.media_attach_read_only, {
					if (!busy) {
						busy = true
						scope.launch { try { attach(prompt) } finally { busy = false } }
					}
				}, enabled = !busy, initialFocus = true)
				is SharedMedia.Pick.Copy -> MediaButton(
					if (kind == StorageMediaKind.Playable) R.string.media_copy_and_play else R.string.media_copy_and_attach, {
					process {
						val name = FileManager.getDisplayName(context, prompt.uri).orEmpty()
						val result = when (kind) {
							StorageMediaKind.DirectoryOrArchive, StorageMediaKind.Archive -> FileManager.importMountArchiveWithResult(context, prompt.uri)
							StorageMediaKind.Tape -> FileManager.importTapeImageWithResult(context, prompt.uri)
							else -> kind.category(name)?.let { FileManager.importFileWithResult(context, prompt.uri, it) }
						}
						if (result is FileManager.ImportResult.NoSpace) SharedMedia.Pick.NoSpace(ImportFeedback.noSpace(result))
						else if (result !is FileManager.ImportResult.Imported || result.notWhdloadGame) SharedMedia.Pick.Unavailable
						else {
							FileRepository.getInstance(context).rescanCategory(kind.category(name) ?: FileCategory.HARD_DRIVES)
							SharedMedia.localPick(kind, File(result.path))
						}
					}
				}, enabled = !busy, initialFocus = true)
				SharedMedia.Pick.NeedsDeviceFolder -> MediaButton(R.string.media_browse_device_storage, {
					pending = null
					picker.browseDevice()
				}, initialFocus = true)
				SharedMedia.Pick.Unavailable, SharedMedia.Pick.Unsupported, is SharedMedia.Pick.MissingCompanion,
				is SharedMedia.Pick.NoSpace ->
					MediaButton(R.string.media_choose_again, { pending = null }, initialFocus = true)
				null -> Unit
			}
		},
		dismissButton = { MediaButton(android.R.string.cancel, { if (prompt == null) onDismiss() else pending = null }, enabled = !busy) }
	)
}

private val StorageMediaKind.titleRes: Int get() = when (this) {
	StorageMediaKind.Floppy -> R.string.media_choose_floppy
	StorageMediaKind.Cd -> R.string.media_choose_cd
	StorageMediaKind.Hardfile -> R.string.media_choose_hardfile
	StorageMediaKind.Directory -> R.string.media_choose_directory
	StorageMediaKind.DirectoryOrArchive -> R.string.media_choose_directory_or_archive
	StorageMediaKind.Archive -> R.string.media_choose_archive
	StorageMediaKind.Tape -> R.string.media_choose_tape
	StorageMediaKind.Playable -> R.string.media_choose_playable
}

@Composable
private fun MediaButton(
	@StringRes label: Int, onClick: () -> Unit, modifier: Modifier = Modifier,
	enabled: Boolean = true, initialFocus: Boolean = false
) {
	val focus = if (initialFocus) {
		val requester = remember { FocusRequester() }
		LaunchedEffect(enabled) { if (enabled) requester.requestFocus() }
		Modifier.focusRequester(requester)
	} else Modifier
	TextButton(onClick = onClick, enabled = enabled, modifier = modifier.then(focus).mediaGamepadClick { if (enabled) onClick() }.dpadFocusIndicator()) {
		Text(stringResource(label))
	}
}

private fun Modifier.mediaGamepadClick(onClick: () -> Unit): Modifier = onPreviewKeyEvent {
	val event = it.nativeKeyEvent
	if (event.keyCode != AndroidKeyEvent.KEYCODE_BUTTON_A) false else {
		if (event.action == AndroidKeyEvent.ACTION_UP) onClick()
		true
	}
}
