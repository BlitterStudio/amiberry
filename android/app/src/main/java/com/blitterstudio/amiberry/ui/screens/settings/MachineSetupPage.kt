package com.blitterstudio.amiberry.ui.screens.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.StorageMediaKind
import com.blitterstudio.amiberry.ui.components.MediaSlot
import com.blitterstudio.amiberry.ui.components.settings.SettingsSection
import com.blitterstudio.amiberry.ui.dpadFocusIndicator
import com.blitterstudio.amiberry.ui.viewmodel.SettingsViewModel

@Composable
internal fun MachineSetupPage(
	viewModel: SettingsViewModel,
	romLabel: String?,
	romImport: @Composable () -> Unit,
	onMoreSettings: (() -> Unit)?,
	onOpenStorage: () -> Unit
) {
	val settings = viewModel.settings
	Column(
		modifier = Modifier.fillMaxWidth().verticalScroll(rememberScrollState())
			.padding(start = 16.dp, top = 8.dp, end = 16.dp, bottom = 16.dp),
		verticalArrangement = Arrangement.spacedBy(12.dp)
	) {
		Row(verticalAlignment = Alignment.CenterVertically) {
			Text(settings.baseModel.displayName, style = MaterialTheme.typography.titleLarge, modifier = Modifier.weight(1f))
			if (onMoreSettings != null) {
				TextButton(onClick = onMoreSettings, modifier = Modifier.dpadFocusIndicator()) {
					Text(stringResource(R.string.settings_setup_more_settings))
				}
			}
		}
		SettingsSection(title = stringResource(R.string.settings_storage_kickstart_rom_title)) {
			Text(
				romLabel ?: stringResource(R.string.settings_setup_rom_missing, settings.baseModel.displayName),
				style = MaterialTheme.typography.bodyMedium,
				color = if (romLabel == null) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface
			)
			romImport()
		}
		SettingsSection(title = stringResource(R.string.settings_setup_boot_media)) {
			if (settings.baseModel.hasCd) {
				CdImageSlot(viewModel, label = stringResource(R.string.settings_storage_cd_image_title))
			} else if (settings.floppy0Type >= 0) {
				val floppies by viewModel.availableFloppies.collectAsState()
				MediaSlot(
					label = stringResource(R.string.settings_storage_drive_df0),
					kind = StorageMediaKind.Floppy,
					files = floppies,
					path = settings.floppy0,
					onSelect = { selection -> viewModel.updateSettings { it.copy(floppy0 = selection.path) } },
					onEject = { viewModel.updateSettings { it.copy(floppy0 = "") } }
				)
			}
			TextButton(onClick = onOpenStorage, modifier = Modifier.dpadFocusIndicator()) {
				Text(stringResource(R.string.settings_setup_storage_settings))
			}
		}
		SettingsSection(title = stringResource(R.string.settings_page_input)) {
			SettingsOptionRow("joyport1", viewModel)
		}
	}
}
