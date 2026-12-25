package com.blitterstudio.amiberry.data

import androidx.annotation.StringRes
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.model.FileCategory
import java.util.Locale

object ImportFeedback {
	/** [argument] fills %1$s, [more] the arguments after it. */
	data class Message(
		@param:StringRes val stringRes: Int,
		val argument: String,
		val more: List<String> = emptyList()
	) {
		/** Every argument, for getString. */
		val args: Array<String> get() = (listOf(argument) + more).toTypedArray()
	}

	fun configImported(fileName: String): Message =
		Message(R.string.msg_intent_imported_config_as, cleanFileName(fileName))

	fun fileImported(fileName: String): Message =
		Message(R.string.msg_intent_imported_file, cleanFileName(fileName))

	fun unsupportedFileType(extension: String): Message =
		Message(R.string.msg_intent_unsupported_file_type, cleanExtension(extension))

	fun importFailed(fileName: String): Message =
		Message(R.string.msg_intent_import_failed, cleanFileName(fileName))

	/**
	 * The copy did not fit, and nothing of it was kept. A hardfile can be attached where
	 * it is instead, on a USB drive too.
	 */
	fun noSpace(result: FileManager.ImportResult.NoSpace): Message {
		val hardfile = result.category == FileCategory.HARD_DRIVES
		val name = cleanFileName(result.safeName)
		val free = formatBytes(result.freeBytes)
		return if (result.requiredBytes == null) {
			Message(if (hardfile) R.string.msg_import_no_space_unknown_hardfile else R.string.msg_import_no_space_unknown, name, listOf(free))
		} else {
			Message(
				if (hardfile) R.string.msg_import_no_space_hardfile else R.string.msg_import_no_space,
				name,
				listOf(formatBytes(result.requiredBytes), free)
			)
		}
	}

	internal fun formatBytes(bytes: Long): String {
		val mb = bytes.coerceAtLeast(0) / (1024.0 * 1024.0)
		return if (mb >= 1024) String.format(Locale.getDefault(), "%.1f GB", mb / 1024)
		else String.format(Locale.getDefault(), "%.0f MB", mb)
	}

	/** Imported, but the archive has no `.slave`: WHDBooter would stop at an AmigaDOS prompt. */
	fun notWhdloadGame(fileName: String): Message =
		Message(R.string.msg_imported_not_whdload, cleanFileName(fileName))

	fun fromImportResult(result: FileManager.ImportResult): Message =
		when (result) {
			is FileManager.ImportResult.Imported ->
				if (result.notWhdloadGame) notWhdloadGame(result.safeName) else fileImported(result.safeName)
			is FileManager.ImportResult.Unsupported -> unsupportedFileType(result.extension)
			is FileManager.ImportResult.Failed -> importFailed(result.safeName)
			is FileManager.ImportResult.NoSpace -> noSpace(result)
		}

	private fun cleanFileName(fileName: String): String =
		fileName.trim().ifBlank { "file" }

	private fun cleanExtension(extension: String): String =
		extension.trim().trimStart('.').lowercase().ifBlank { "unknown" }
}
