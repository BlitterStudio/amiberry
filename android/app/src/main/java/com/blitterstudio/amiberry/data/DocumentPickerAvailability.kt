package com.blitterstudio.amiberry.data

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import com.blitterstudio.amiberry.ui.isTvDevice

/**
 * Whether the system document picker is the way to open files or folders. Google TV
 * resolves ACTION_OPEN_DOCUMENT to a stub that only says "You don't have an app that can
 * do this". Other TVs (the Shield) have the real picker, but its side panel, where the
 * USB drives are, takes no D-pad focus. The launcher offers its own browser of the
 * device's storage on every TV instead; [hasSystemPicker] is the fallback where that
 * browser cannot get access.
 */
object DocumentPickerAvailability {

	private const val TV_FRAMEWORK_STUBS_PACKAGE = "com.android.tv.frameworkpackagestubs"

	fun canOpenDocuments(context: Context): Boolean = !isTvDevice(context) && hasSystemPicker(context)

	fun canOpenDocumentTree(context: Context): Boolean =
		!isTvDevice(context) && resolves(context, Intent(Intent.ACTION_OPEN_DOCUMENT_TREE))

	/** A real document picker is installed, whether or not a remote can work it. */
	fun hasSystemPicker(context: Context): Boolean =
		resolves(context, Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"))

	/**
	 * [intent] would open the TV stub that only apologises. An intent that resolves to
	 * nothing is no stub: package visibility can hide the system's own settings screens.
	 */
	internal fun opensTvStub(context: Context, intent: Intent): Boolean =
		resolvedPackage(context, intent) == TV_FRAMEWORK_STUBS_PACKAGE

	/** A picker resolved to [packageName] (null: nothing resolved) can really pick documents. */
	internal fun isUsablePicker(packageName: String?): Boolean =
		packageName != null && packageName != TV_FRAMEWORK_STUBS_PACKAGE

	private fun resolves(context: Context, intent: Intent): Boolean =
		isUsablePicker(resolvedPackage(context, intent))

	private fun resolvedPackage(context: Context, intent: Intent): String? =
		context.packageManager
			.resolveActivity(intent, PackageManager.MATCH_DEFAULT_ONLY)
			?.activityInfo
			?.packageName
}
