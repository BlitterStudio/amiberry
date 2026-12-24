package com.blitterstudio.amiberry.data

import androidx.annotation.StringRes
import com.blitterstudio.amiberry.R

object ImportBatchFeedback {

	data class Message(
		@param:StringRes val stringRes: Int,
		val args: List<Int>
	)

	fun messageFor(results: List<FileManager.ImportResult>): Message {
		val imported = results.count { it is FileManager.ImportResult.Imported }
		val unsupported = results.count { it is FileManager.ImportResult.Unsupported }
		val noSpace = results.count { it is FileManager.ImportResult.NoSpace }
		val failed = results.count { it is FileManager.ImportResult.Failed } + noSpace
		val total = results.size

		return when {
			total == 0 -> Message(R.string.msg_import_folder_no_supported_files, emptyList())
			noSpace > 0 -> Message(R.string.msg_imported_multiple_no_space, listOf(imported, total, noSpace))
			imported == total -> Message(R.string.msg_imported_multiple, listOf(imported, total))
			imported == 0 -> Message(R.string.msg_imported_none, listOf(unsupported, failed))
			else -> Message(R.string.msg_imported_multiple_with_failures, listOf(imported, total, unsupported, failed))
		}
	}
}
