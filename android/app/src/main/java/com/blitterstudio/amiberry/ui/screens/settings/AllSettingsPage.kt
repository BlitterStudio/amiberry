package com.blitterstudio.amiberry.ui.screens.settings

import androidx.annotation.StringRes
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.Search
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.focusRestorer
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.model.MountDefaults
import com.blitterstudio.amiberry.data.model.SettingsSchema
import com.blitterstudio.amiberry.ui.components.settings.ReasonText
import com.blitterstudio.amiberry.ui.components.settings.SettingSwitchRow
import com.blitterstudio.amiberry.ui.components.settings.settingsSchema
import com.blitterstudio.amiberry.ui.dpadFocusIndicator
import com.blitterstudio.amiberry.ui.dpadVerticalMovesFocus
import com.blitterstudio.amiberry.ui.hasTouchScreen
import com.blitterstudio.amiberry.ui.rememberDpadTypingGate
import com.blitterstudio.amiberry.ui.viewmodel.SettingsViewModel

/** One group's rows on the All Settings page. */
private data class AllSettingsSection(
	val group: String,
	@param:StringRes val titleRes: Int,
	val rows: List<SettingsSchema.Option>,
	/** Why the unavailable rows are, once each (SettingsGroups.constraintNotes). */
	val notes: List<String>
)

/**
 * The All Settings page: every listed option the launcher's rows can edit,
 * grouped by layer group, searchable over the label, help and id (the
 * Apple app's SearchResultsView). Options the launcher manages itself
 * (SettingsGroups.managed) have no working control and do not show; the
 * options whose working control is one of the pages' own rows (the joyport
 * devices, the shader) get that row here too. The "Only changed" toggle
 * leaves the options that differ from what Review changes compares with
 * (the open configuration as last saved, or the model's preset).
 * A search also links to page sections and actions that do not have their own row.
 */
@Composable
internal fun AllSettingsPage(
	viewModel: SettingsViewModel,
	pageFocus: FocusRequester,
	onOpenLink: (SettingsSearchLink) -> Unit
) {
	val schema = settingsSchema() ?: return
	val settings = viewModel.settings
	val state = remember(settings, schema) { settings.schemaState(schema) }
	var query by rememberSaveable { mutableStateOf("") }
	var onlyChanged by rememberSaveable { mutableStateOf(false) }
	val resultList = rememberLazyListState()
	fun updateQuery(value: String) {
		query = value
		// LazyColumn otherwise preserves the first visible key when matches change.
		resultList.requestScrollToItem(0)
	}
	// The IDs "Only changed" matched when it was turned on, kept until it is
	// turned off or the query changes: editing a row back to its saved value
	// must not take the row (and the D-pad focus on it) away mid-edit.
	var frozenChanged by remember { mutableStateOf<Set<String>?>(null) }
	LaunchedEffect(onlyChanged, query) {
		frozenChanged = if (onlyChanged) {
			viewModel.changeSummary.mapNotNull { it.optionId }.toSet()
		} else {
			null
		}
	}
	val terms = query.trim().lowercase().split(' ').filter { it.isNotEmpty() }
	val keyboard = LocalSoftwareKeyboardController.current
	val links = if (terms.isEmpty() || onlyChanged) emptyList() else SettingsSearchLink.entries.filter { link ->
		val title = stringResource(link.labelRes)
		val page = stringResource(link.page.titleRes)
		val alias = link.aliasRes?.let { stringResource(it) }.orEmpty()
		if (!terms.all { title.contains(it, ignoreCase = true) || page.contains(it, ignoreCase = true) ||
			alias.contains(it, ignoreCase = true) }) return@filter false
		when (link) {
			SettingsSearchLink.CustomControls -> schema.customControls.isNotEmpty()
			else -> link.mountKind?.let { MountDefaults.canAdd(it, settings, schema) } ?: true
		}
	}
	// The shader row offers the catalog's entries, so it needs them scanned.
	LaunchedEffect(viewModel) {
		viewModel.refreshShaderCatalog()
	}
	// The rows of every group that has a match, in the layer's order
	// (SettingsGroups.allSettingsRows: coupled pairs as one row, the managed
	// options left out), and the memory boards a page shows only while in
	// use listed too. Rows the pages hide on this device (the registry's
	// shows rules) are left out here as well.
	val touch = hasTouchScreen()
	val sections = remember(settings, schema, terms, onlyChanged, frozenChanged, touch) {
		val changed = frozenChanged
		fun matches(id: String): Boolean {
			if (!SettingsOptionRows.shows(id, settings, touch)) return false
			if (onlyChanged && id !in changed.orEmpty()) return false
			if (terms.isEmpty()) return true
			val option = schema.option(id) ?: return false
			val text = "${option.label} ${option.help.orEmpty()} $id".lowercase()
			return terms.all { text.contains(it) }
		}
		SettingsGroups.groupsOf(SettingsPage.AllSettings, schema).mapNotNull { group ->
			val rows = SettingsGroups.allSettingsRows(schema, group, ::matches)
			if (rows.isEmpty()) {
				null
			} else {
				AllSettingsSection(
					group = group,
					titleRes = SettingsGroups.titleRes(group),
					rows = rows,
					notes = SettingsGroups.constraintNotes(rows) {
						SettingsControlAvailability.isAvailable(state, it, schema)
					}
				)
			}
		}
	}

	Column(
		modifier = Modifier
			.fillMaxSize()
			// Right from the side list and Up from Start enter here, at the
			// control last focused, even when no section matched.
			.focusRequester(pageFocus)
			.focusRestorer()
	) {
		val typingGate = rememberDpadTypingGate()
		Column(
			modifier = Modifier
				.fillMaxWidth()
				.padding(start = 16.dp, top = 16.dp, end = 16.dp),
			verticalArrangement = Arrangement.spacedBy(8.dp)
		) {
			OutlinedTextField(
				value = query,
				onValueChange = ::updateQuery,
				label = { Text(stringResource(R.string.settings_search_all_label)) },
				leadingIcon = { Icon(Icons.Default.Search, contentDescription = null) },
				trailingIcon = {
					if (query.isNotBlank()) {
						IconButton(
							onClick = { updateQuery("") },
							modifier = Modifier.dpadFocusIndicator()
						) {
							Icon(Icons.Default.Close, contentDescription = stringResource(R.string.action_clear_search))
						}
					}
				},
				singleLine = true,
				readOnly = typingGate.readOnly,
				keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
				keyboardActions = KeyboardActions(onSearch = { typingGate.stopTyping() }, onDone = { typingGate.stopTyping() }),
				modifier = Modifier
					.fillMaxWidth()
					.dpadVerticalMovesFocus()
					.then(typingGate.modifier)
			)
			SettingSwitchRow(
				label = stringResource(R.string.settings_only_changed),
				checked = onlyChanged,
				onCheckedChange = {
					onlyChanged = it
					resultList.requestScrollToItem(0)
				}
			)
		}

		if (sections.isEmpty() && links.isEmpty()) {
			Text(
				stringResource(R.string.settings_search_no_matches),
				style = MaterialTheme.typography.bodyLarge,
				color = MaterialTheme.colorScheme.onSurfaceVariant,
				modifier = Modifier.padding(16.dp)
			)
		} else {
			LazyColumn(
				state = resultList,
				modifier = Modifier
					.weight(1f)
					.fillMaxWidth()
					.focusRestorer(),
				contentPadding = PaddingValues(start = 16.dp, top = 16.dp, end = 16.dp, bottom = 120.dp),
				verticalArrangement = Arrangement.spacedBy(8.dp)
			) {
				if (links.isNotEmpty()) {
					item(key = "search-links", contentType = "header") {
						Text(stringResource(R.string.settings_search_links), style = MaterialTheme.typography.titleMedium)
					}
					items(links, key = { "link-${it.name}" }, contentType = { "link" }) { link ->
						ListItem(
							headlineContent = { Text(stringResource(link.labelRes)) },
							supportingContent = { Text(stringResource(link.page.titleRes)) },
							trailingContent = { Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, contentDescription = null) },
							modifier = Modifier.dpadFocusIndicator().clickable(role = Role.Button) {
								keyboard?.hide()
								onOpenLink(link)
							}
						)
					}
				}
				sections.forEach { section ->
					item(key = "header-${section.group}", contentType = "header") {
						Text(
							stringResource(section.titleRes),
							style = MaterialTheme.typography.titleMedium,
							modifier = Modifier.padding(top = 8.dp)
						)
					}
					items(section.rows, key = { it.id }, contentType = { "row" }) { option ->
						SettingsOptionRow(
							id = option.id,
							viewModel = viewModel,
							sectionTitle = stringResource(section.titleRes)
						)
					}
					if (section.notes.isNotEmpty()) {
						item(key = "footer-${section.group}", contentType = "footer") {
							ReasonText(section.notes.joinToString("\n"))
						}
					}
				}
			}
		}
	}
}
