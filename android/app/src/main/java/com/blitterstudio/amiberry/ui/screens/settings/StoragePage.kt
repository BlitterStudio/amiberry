package com.blitterstudio.amiberry.ui.screens.settings

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Album
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Eject
import androidx.compose.material.icons.filled.ExpandLess
import androidx.compose.material.icons.filled.ExpandMore
import androidx.compose.material.icons.filled.SaveAlt
import androidx.compose.material.icons.filled.Storage
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import com.blitterstudio.amiberry.data.model.EmulatorSettings
import com.blitterstudio.amiberry.data.model.MountDefaults
import com.blitterstudio.amiberry.data.model.MountEntry
import com.blitterstudio.amiberry.data.model.MountKind
import com.blitterstudio.amiberry.data.model.MountNames
import com.blitterstudio.amiberry.data.model.SettingsSchema
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenu
import androidx.compose.material3.ExposedDropdownMenuAnchorType
import androidx.compose.material3.ExposedDropdownMenuBox
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedCard
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.blitterstudio.amiberry.R
import com.blitterstudio.amiberry.data.ContentFolders
import com.blitterstudio.amiberry.data.HardfileCreator
import com.blitterstudio.amiberry.data.FileRepository
import com.blitterstudio.amiberry.data.model.AmigaFile
import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.data.model.LauncherChoices
import com.blitterstudio.amiberry.data.model.ModelRomAvailability
import com.blitterstudio.amiberry.data.model.RomIdentity
import com.blitterstudio.amiberry.ui.components.MediaChooser
import com.blitterstudio.amiberry.ui.components.MediaSlot
import com.blitterstudio.amiberry.data.SharedMedia
import com.blitterstudio.amiberry.data.MediaSelection
import com.blitterstudio.amiberry.data.StorageMediaKind
import com.blitterstudio.amiberry.ui.components.settings.SchemaChoiceRow
import com.blitterstudio.amiberry.ui.components.settings.SettingSwitchRow
import com.blitterstudio.amiberry.ui.components.settings.SupportingText
import com.blitterstudio.amiberry.ui.components.settings.schemaLabel
import com.blitterstudio.amiberry.ui.components.settings.schemaOption
import com.blitterstudio.amiberry.ui.components.settings.settingsSchema
import com.blitterstudio.amiberry.ui.dpadFocusIndicator
import com.blitterstudio.amiberry.ui.dpadArrowsMoveFocus
import com.blitterstudio.amiberry.ui.dpadFieldFocusIndicator
import com.blitterstudio.amiberry.ui.dpadVerticalMovesFocus
import com.blitterstudio.amiberry.ui.components.settings.dpadMenuItemInitialFocus
import com.blitterstudio.amiberry.ui.rememberDpadTypingGate
import com.blitterstudio.amiberry.ui.launchImportGuarded
import com.blitterstudio.amiberry.ui.rememberImportInFlightGuard
import com.blitterstudio.amiberry.ui.viewmodel.SettingsViewModel
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File

private const val EMPTY_CD_DRIVE = "empty"

/** Separate the disc from native CD drive options, following parse_cdimage_entry. */
internal fun cdImageFilePath(value: String): String {
	val path = if (value.startsWith('"')) {
		val close = value.indexOf('"', startIndex = 1)
		value.substring(1, if (close == -1) value.length else close)
	} else {
		val comma = value.lastIndexOf(',')
		if (comma >= 0 && value.lastIndexOf('.') < comma) value.substring(0, comma) else value
	}
	return if (path == "." || path.equals(EMPTY_CD_DRIVE, true) || path.equals("autodetect", true)) "" else path
}

@Composable
internal fun StoragePage(
	viewModel: SettingsViewModel,
	searchLink: SettingsSearchLink?,
	onSearchLinkHandled: () -> Unit
) {
	val context = LocalContext.current
	val mediaRepository = remember(context) { FileRepository.getInstance(context) }
	val mountSchema = settingsSchema()
	val settings = viewModel.settings
	val floppies by viewModel.availableFloppies.collectAsState()
	val hardDrives by viewModel.availableHardDrives.collectAsState()
	val libraryArchives by mediaRepository.whdloadGames.collectAsState()
	val scope = rememberCoroutineScope()
	val creationGuard = rememberImportInFlightGuard()
	val addDriveFocus = remember { FocusRequester() }
	val otherDriveFocus = remember { FocusRequester() }
	val inputMode = LocalInputModeManager.current
	val newDriveFocus = remember { FocusRequester() }
	var focusAfterMountChange by remember { mutableStateOf<FocusRequester?>(null) }
	var expandedMount by rememberSaveable { mutableStateOf<Int?>(null) }
	var mountSource by rememberSaveable { mutableStateOf<MountSource?>(null) }
	var creatingHardfile by rememberSaveable { mutableStateOf(false) }
	var hardfileError by remember { mutableStateOf<Int?>(null) }
	val archives = if (mountSource == MountSource.Archive || mountSource == MountSource.Tape ||
		settings.hardDrives.any { it.kind == MountKind.Directory || it.kind == MountKind.Tape }
	) {
		remember(libraryArchives, floppies) {
			when {
				libraryArchives.isEmpty() -> floppies
				floppies.isEmpty() -> libraryArchives
				else -> libraryArchives + floppies
			}
		}
	} else emptyList()

	fun addMount(kind: MountKind, selection: MediaSelection? = null) {
		val countBefore = viewModel.settings.hardDrives.size
		viewModel.updateSettings { current ->
			MountDefaults.added(
				current, kind, selection?.path.orEmpty(), mountSchema,
				geometry = selection?.hardfileGeometry, readOnly = selection?.readOnly == true
			)
		}
		if (viewModel.settings.hardDrives.size > countBefore) focusAfterMountChange = newDriveFocus
	}

	LaunchedEffect(settings.hardDrives.size) {
		focusAfterMountChange?.requestFocus()
		focusAfterMountChange = null
	}

	// Search opens the same chooser as the button. A mount is added only after a selection.
	LaunchedEffect(searchLink) {
		val kind = searchLink?.mountKind ?: return@LaunchedEffect
		if (inputMode.inputMode == InputMode.Keyboard) {
			// Set focus in Storage before the dialog takes window focus. Otherwise
			// the sidebar can reclaim focus and reselect All Settings.
			withFrameNanos { }
			val returnFocus = if (kind == MountKind.Hardfile) addDriveFocus else otherDriveFocus
			returnFocus.requestFocus()
		}
		when (searchLink) {
			SettingsSearchLink.AddHardfile -> mountSource = MountSource.Hardfile
			SettingsSearchLink.CreateHardfile -> creatingHardfile = true
			SettingsSearchLink.AddDirectory -> mountSource = MountSource.Directory
			SettingsSearchLink.AddArchive -> mountSource = MountSource.Archive
			SettingsSearchLink.AddTape -> mountSource = MountSource.Tape
			else -> return@LaunchedEffect
		}
		onSearchLinkHandled()
	}

	mountSource?.let { source ->
		MediaChooser(
			kind = source.mediaKind,
			files = if (source == MountSource.Hardfile) hardDrives else archives,
			onDismiss = { mountSource = null },
			onSelect = { selection ->
				mountSource = null
				addMount(source.kind, selection)
			},
			onCreate = if (source == MountSource.Hardfile) {
				{
					mountSource = null
					creatingHardfile = true
				}
			} else null
		)
	}

	if (creatingHardfile) {
		HardfileCreateDialog(
			error = hardfileError,
			busy = creationGuard.isImporting,
			onDismiss = {
				creatingHardfile = false
				hardfileError = null
			},
			onCreate = { name, sizeMb, dynamic ->
				scope.launchImportGuarded(creationGuard) {
					hardfileError = null
					val selection = runCatching {
						withContext(Dispatchers.IO) {
							val extension = name.substringAfterLast('.', "")
							val stem = if (extension.equals("hdf", true) || extension.equals("vhd", true)) {
								name.substringBeforeLast('.')
							} else name
							val targetName = "$stem.${if (dynamic) "vhd" else "hdf"}"
							val file = HardfileCreator.create(
								ContentFolders.categoryDir(context, FileCategory.HARD_DRIVES).resolve(targetName),
								sizeMb.toLong() * 1024 * 1024,
								dynamic
							)
							MediaSelection(file.path, false, FileCategory.HARD_DRIVES, MountDefaults.hdfGeometry(file.path))
						}
					}.getOrElse {
						if (it is CancellationException) throw it
						hardfileError = R.string.settings_storage_create_failed
						return@launchImportGuarded
					}
					creatingHardfile = false
					addMount(MountKind.Hardfile, selection)
					mediaRepository.rescanCategory(FileCategory.HARD_DRIVES)
				}
			}
		)
	}

	Column(
		modifier = Modifier
			.fillMaxWidth()
			.verticalScroll(rememberScrollState())
			.padding(start = 16.dp, top = 16.dp, end = 16.dp, bottom = 120.dp),
		verticalArrangement = Arrangement.spacedBy(16.dp)
	) {
		OutlinedCard(modifier = Modifier.fillMaxWidth()) {
			Column(modifier = Modifier.padding(16.dp)) {
				StorageHeading(Icons.Default.Storage, stringResource(R.string.settings_storage_hard_drives_title))
				TextButton(
					onClick = { mountSource = MountSource.Hardfile },
					enabled = MountDefaults.canAdd(MountKind.Hardfile, settings, mountSchema),
					modifier = Modifier.fillMaxWidth().focusRequester(addDriveFocus).dpadFocusIndicator()
				) {
					Icon(Icons.Default.Add, contentDescription = null, modifier = Modifier.size(18.dp))
					Spacer(modifier = Modifier.width(4.dp))
					Text(stringResource(R.string.settings_storage_add_hard_drive), modifier = Modifier.weight(1f))
				}
				OtherDriveMenu(
					canAddDirectory = MountDefaults.canAdd(MountKind.Directory, settings, mountSchema),
					canAddCd = MountDefaults.canAdd(MountKind.Cd, settings, mountSchema),
					canAddTape = MountDefaults.canAdd(MountKind.Tape, settings, mountSchema),
					onAddSource = { mountSource = it },
					onAddCd = { addMount(MountKind.Cd) },
					modifier = Modifier.focusRequester(otherDriveFocus)
				)

				settings.hardDrives.forEachIndexed { index, drive ->
					HorizontalDivider(modifier = Modifier.padding(top = 8.dp))
					MountRow(
						settings = settings,
						schema = mountSchema,
						index = index,
						drive = drive,
						files = if (drive.kind == MountKind.Hardfile) hardDrives else archives,
						expanded = expandedMount == index,
						onToggle = { expandedMount = if (expandedMount == index) null else index },
						onEdit = { change ->
							viewModel.updateSettings { s -> s.copy(hardDrives = s.hardDrives.updatedAt(index, change)) }
						},
						onRemove = {
							expandedMount = expandedMount?.let {
								when {
									it > index -> it - 1
									it == index -> null
									else -> it
								}
							}
							focusAfterMountChange = addDriveFocus
							viewModel.updateSettings { s -> s.copy(hardDrives = s.hardDrives.removedAt(index)) }
						},
						modifier = if (index == settings.hardDrives.lastIndex) Modifier.focusRequester(newDriveFocus) else Modifier
					)
				}
			}
		}

		OutlinedCard(modifier = Modifier.fillMaxWidth()) {
			Column(modifier = Modifier.padding(16.dp)) {
				StorageHeading(Icons.Default.Album, stringResource(R.string.settings_storage_cd_image_title))
				Spacer(modifier = Modifier.height(8.dp))
				CdImageSlot(viewModel)
				SchemaGroupInlineRows("cd", viewModel)
			}
		}

		OutlinedCard(modifier = Modifier.fillMaxWidth()) {
			Column(modifier = Modifier.padding(16.dp)) {
				StorageHeading(Icons.Default.SaveAlt, stringResource(R.string.settings_storage_floppy_drives_title))
				Spacer(modifier = Modifier.height(8.dp))
				for (index in shownFloppyDrives(viewModel, 0..3)) {
					FloppyDriveRow(
						index = index,
						label = stringResource(driveLabelRes(index)),
						files = floppies,
						selectedPath = settings.drivePath(index),
						driveType = settings.driveType(index),
						// DF1 is off on most machines: its type is what turns it on.
						showType = viewModel.showAdvanced || index == 1,
						onSelect = { path -> viewModel.updateSettings { s -> s.withDrivePath(index, path) } },
						onClear = { viewModel.updateSettings { s -> s.withDrivePath(index, "") } },
						onTypeChange = { type -> viewModel.updateSettings { s -> s.withDriveType(index, type) } }
					)
					Spacer(modifier = Modifier.height(8.dp))
				}
				SchemaGroupInlineRows("floppy", viewModel)
			}
		}

		if (viewModel.showAdvanced) {
			DiskSwapperSection(viewModel, settingsSearchAnchor(searchLink == SettingsSearchLink.DiskSwapper, onSearchLinkHandled))
		}

		SettingsGroups.placementOf(SettingsPage.Storage, "filesystem")?.let { SchemaGroupSection(it, viewModel) }
	}
}

@Composable
private fun StorageHeading(icon: ImageVector, title: String) {
	Row(verticalAlignment = Alignment.CenterVertically) {
		Icon(icon, contentDescription = null, modifier = Modifier.size(20.dp))
		Spacer(modifier = Modifier.width(8.dp))
		Text(title, style = MaterialTheme.typography.titleMedium)
	}
}

@Composable
private fun OtherDriveMenu(
	canAddDirectory: Boolean,
	canAddCd: Boolean,
	canAddTape: Boolean,
	onAddSource: (MountSource) -> Unit,
	onAddCd: () -> Unit,
	modifier: Modifier
) {
	var expanded by remember { mutableStateOf(false) }
	Box(modifier = Modifier.fillMaxWidth()) {
		TextButton(
			onClick = { expanded = true },
			enabled = canAddDirectory || canAddCd || canAddTape,
			modifier = modifier.fillMaxWidth().dpadFocusIndicator()
		) {
			Text(stringResource(R.string.storage_editor_add_other_drive), modifier = Modifier.weight(1f))
			Icon(Icons.Default.ExpandMore, contentDescription = null)
		}
		DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
			DropdownMenuItem(
				text = { Text(stringResource(R.string.settings_storage_add_directory)) },
				enabled = canAddDirectory,
				modifier = Modifier.dpadMenuItemInitialFocus(canAddDirectory),
				onClick = {
					expanded = false
					onAddSource(MountSource.Directory)
				}
			)
			DropdownMenuItem(
				text = { Text(stringResource(R.string.settings_storage_add_archive)) },
				enabled = canAddDirectory,
				onClick = {
					expanded = false
					onAddSource(MountSource.Archive)
				}
			)
			DropdownMenuItem(
				text = { Text(stringResource(R.string.settings_storage_add_cd_drive)) },
				enabled = canAddCd,
				modifier = Modifier.dpadMenuItemInitialFocus(!canAddDirectory && canAddCd),
				onClick = {
					expanded = false
					onAddCd()
				}
			)
			DropdownMenuItem(
				text = { Text(stringResource(R.string.settings_storage_add_tape_drive)) },
				enabled = canAddTape,
				modifier = Modifier.dpadMenuItemInitialFocus(!canAddDirectory && !canAddCd && canAddTape),
				onClick = {
					expanded = false
					onAddSource(MountSource.Tape)
				}
			)
		}
	}
}

/** Show the filled slots and one empty slot for the next image. */
@Composable
private fun DiskSwapperSection(viewModel: SettingsViewModel, firstSlotModifier: Modifier) {
	if (settingsSchema() == null) return
	val settings = viewModel.settings
	val floppies by viewModel.availableFloppies.collectAsState()
	val filled = DISK_SWAPPER_IDS.indexOfLast { !settings.optionValue(it).isNullOrEmpty() }
	var shownOnEject by remember { mutableIntStateOf(0) }
	val shown = minOf(maxOf(filled + 2, shownOnEject), DISK_SWAPPER_IDS.size)

	OutlinedCard(modifier = Modifier.fillMaxWidth()) {
		Column(modifier = Modifier.padding(16.dp)) {
			Text(
				stringResource(R.string.settings_storage_diskswapper_title),
				style = MaterialTheme.typography.titleMedium
			)
			Spacer(modifier = Modifier.height(8.dp))
			for (index in 0 until shown) {
				val id = DISK_SWAPPER_IDS[index]
				MediaSlot(
					label = stringResource(R.string.overlay_swapper_slot, index + 1),
					kind = StorageMediaKind.Floppy,
					files = floppies,
					path = settings.optionValue(id).orEmpty(),
					onSelect = { selection -> viewModel.updateSettings { it.withOption(id, selection.path) } },
					onEject = {
						shownOnEject = maxOf(shownOnEject, index + 1)
						viewModel.updateSettings { it.withOption(id, "") }
					},
					modifier = if (index == 0) firstSlotModifier else Modifier
				)
				Spacer(modifier = Modifier.height(8.dp))
			}
			Text(
				stringResource(R.string.settings_storage_diskswapper_footer),
				style = MaterialTheme.typography.bodySmall,
				color = MaterialTheme.colorScheme.onSurfaceVariant
			)
		}
	}
}

/** The disk swapper entries a configuration keeps (AMIBERRY_ACTIONS_SWAPPER_ENTRIES). */
internal const val DISK_SWAPPER_SLOTS = 20
private val DISK_SWAPPER_IDS = List(DISK_SWAPPER_SLOTS) { "diskimage$it" }

/**
 * The Kickstart picker: the installed Kickstarts that work in the machine, by
 * what they are, with the built-in AROS (where it can stand in) and an empty
 * (the model's own) entry; the other ROM files stay one step away. The
 * Overview leads with it, and the Hardware page's ROMs section re-shows it
 * (the Apple Hardware page's first ROM row).
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun KickstartRomRow(viewModel: SettingsViewModel) {
	val roms by viewModel.availableRoms.collectAsState()
	val settings = viewModel.settings
	val model = settings.baseModel
	val fitting = remember(roms, model) { ModelRomAvailability.kickstartsFor(model, roms) }
	if (!shouldShowStorageFileDropdown(roms, settings.romFile)) {
		Text(
			stringResource(R.string.settings_storage_no_roms_found),
			style = MaterialTheme.typography.bodySmall,
			color = MaterialTheme.colorScheme.error
		)
	} else {
		FileDropdown(
			label = schemaLabel("kickstart_rom_file"),
			files = fitting,
			otherFiles = remember(roms, fitting) { kickstartRomFiles(roms) - fitting.toSet() },
			machineName = model.displayName,
			selectedPath = settings.romFile,
			onSelect = { path -> viewModel.updateSettings { s -> s.withKickstartRom(path) } },
			onClear = { viewModel.updateSettings { s -> s.copy(romFile = "") } },
			emptyLabel = stringResource(R.string.settings_storage_rom_automatic),
			extraPaths = if (ModelRomAvailability.canBootAros(model) && ModelRomAvailability.hasBuiltInAros(roms)) {
				listOf(ModelRomAvailability.arosRomFile)
			} else {
				emptyList()
			},
			help = schemaOption("kickstart_rom_file")?.help?.takeIf { it.isNotBlank() },
			fileLabel = { romLabel(it) },
			pathLabel = { path -> romPathLabel(path, roms) }
		)
	}
}

/** The extended ROM picker, for a machine that has one (CDTV, CD32) or a configuration that names one. */
@Composable
internal fun ExtendedRomRow(viewModel: SettingsViewModel) {
	val roms by viewModel.availableRoms.collectAsState()
	val settings = viewModel.settings
	val model = settings.baseModel
	if (!ModelRomAvailability.usesExtendedRom(model) && settings.romExtFile.isBlank()) return
	val fitting = remember(roms, model) { ModelRomAvailability.extendedRomsFor(model, roms) }
	FileDropdown(
		label = schemaLabel("kickstart_ext_rom_file"),
		files = fitting,
		otherFiles = remember(roms, fitting) { kickstartRomFiles(roms) - fitting.toSet() },
		machineName = model.displayName,
		selectedPath = settings.romExtFile,
		onSelect = { path -> viewModel.updateSettings { it.copy(romExtFile = path) } },
		onClear = { viewModel.updateSettings { it.copy(romExtFile = "") } },
		fileLabel = { romLabel(it) },
		pathLabel = { romPathLabel(it, roms) }
	)
}

internal fun shouldShowStorageFileDropdown(files: List<AmigaFile>, selectedPath: String): Boolean =
	files.isNotEmpty() || selectedPath.isNotBlank()

/**
 * The installed ROMs the Kickstart list offers as files. The two AROS files
 * are left out: neither boots on its own as a Kickstart, so AROS is offered
 * once as [ModelRomAvailability.arosRomFile] instead.
 */
internal fun kickstartRomFiles(roms: List<AmigaFile>): List<AmigaFile> =
	roms.filter { rom ->
		!FileCategory.isRomKeyFileName(rom.name) && ModelRomAvailability.romIdentity(rom) !is RomIdentity.BuiltInAros
	}

/**
 * [path] as the Kickstart. AROS brings its own extension ROM, so picking it
 * clears kickstart_ext_rom_file; another Kickstart keeps the extended ROM.
 */
internal fun EmulatorSettings.withKickstartRom(path: String): EmulatorSettings =
	if (ModelRomAvailability.isBuiltInArosRom(path)) copy(romFile = path, romExtFile = "") else copy(romFile = path)

/** A scanned ROM by what it is: its Kickstart name, or its file name. */
@Composable
internal fun romLabel(rom: AmigaFile): String = when (val identity = ModelRomAvailability.romIdentity(rom)) {
	is RomIdentity.Kickstart -> identity.displayName
	RomIdentity.BuiltInAros, RomIdentity.Unknown -> rom.name
}

/**
 * A kickstart_rom_file value by what it boots: the built-in AROS, a scanned
 * ROM by [romLabel], or else its file name (an AROS file named directly,
 * which does not boot AROS, reads as that file).
 */
@Composable
internal fun romPathLabel(path: String, roms: List<AmigaFile>): String = when {
	ModelRomAvailability.isBuiltInArosRom(path) -> stringResource(R.string.rom_aros_builtin)
	else -> roms.firstOrNull { it.path == path }?.let { romLabel(it) } ?: LauncherChoices.fileName(path)
}

/**
 * A file picked from [files], or none ([emptyLabel]). [extraPaths] are
 * values that are no scanned file (the built-in AROS), listed after the
 * empty entry and read by [pathLabel]; [help] shows under the row.
 * [otherFiles], which do not suit [machineName], show only once asked for.
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
internal fun FileDropdown(
	label: String,
	files: List<AmigaFile>,
	selectedPath: String,
	onSelect: (String) -> Unit,
	onClear: () -> Unit,
	emptyLabel: String = stringResource(R.string.placeholder_none),
	extraPaths: List<String> = emptyList(),
	help: String? = null,
	otherFiles: List<AmigaFile> = emptyList(),
	machineName: String = "",
	fileLabel: @Composable (AmigaFile) -> String = { it.name },
	pathLabel: @Composable (String) -> String = { LauncherChoices.fileName(it) }
) {
	var expanded by remember { mutableStateOf(false) }
	var showOthers by remember(expanded) { mutableStateOf(false) }
	val selectedName = if (selectedPath.isEmpty()) emptyLabel else pathLabel(selectedPath)

	Column(modifier = Modifier.fillMaxWidth()) {
		Row(
			modifier = Modifier.fillMaxWidth(),
			verticalAlignment = Alignment.CenterVertically
		) {
			ExposedDropdownMenuBox(
				expanded = expanded,
				onExpandedChange = { expanded = it },
				modifier = Modifier.weight(1f)
			) {
				OutlinedTextField(
					value = selectedName,
					onValueChange = {},
					readOnly = true,
					label = { Text(label) },
					trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = expanded) },
					modifier = Modifier
						.dpadFieldFocusIndicator()
						.dpadArrowsMoveFocus()
						.menuAnchor(ExposedDropdownMenuAnchorType.PrimaryNotEditable)
						.fillMaxWidth()
				)
				ExposedDropdownMenu(
					expanded = expanded,
					onDismissRequest = { expanded = false }
				) {
					DropdownMenuItem(
						text = { Text(emptyLabel) },
						modifier = Modifier.dpadMenuItemInitialFocus(selectedPath.isEmpty()),
						onClick = {
							onClear()
							expanded = false
						}
					)
					extraPaths.forEach { path ->
						DropdownMenuItem(
							text = { Text(pathLabel(path)) },
							modifier = Modifier.dpadMenuItemInitialFocus(path == selectedPath),
							onClick = {
								onSelect(path)
								expanded = false
							}
						)
					}
					// Two dumps of one ROM read alike: their file names tell them apart.
					val labels = (files + otherFiles).associateWith { fileLabel(it) }
					val repeated = labels.values.groupingBy { it }.eachCount().filterValues { it > 1 }.keys
					val fileItem: @Composable (AmigaFile) -> Unit = { file ->
						val name = labels.getValue(file)
						DropdownMenuItem(
							text = {
								Text(if (name in repeated && name != file.name) stringResource(R.string.rom_file_detail, name, file.name) else name)
							},
							modifier = Modifier.dpadMenuItemInitialFocus(file.path == selectedPath),
							onClick = {
								onSelect(file.path)
								expanded = false
							}
						)
					}
					files.forEach { fileItem(it) }
					if (otherFiles.isNotEmpty()) {
						// Keeps its place (and the D-pad focus) as the others open below it.
						DropdownMenuItem(
							text = {
								Text(
									if (showOthers) stringResource(R.string.rom_hide_others, machineName)
									else stringResource(R.string.rom_show_others, otherFiles.size),
									color = MaterialTheme.colorScheme.primary
								)
							},
							onClick = { showOthers = !showOthers }
						)
						if (showOthers) otherFiles.forEach { fileItem(it) }
					}
				}
			}
			if (selectedPath.isNotEmpty()) {
				IconButton(
					onClick = onClear,
					modifier = Modifier.dpadFocusIndicator()
				) {
					Icon(Icons.Default.Eject, contentDescription = stringResource(R.string.action_eject_named, selectedName))
				}
			}
		}
		if (help != null) SupportingText(help)
	}
}

/** The floppy drives a page shows of [drives]: without Advanced options DF0, DF1 and any other the machine has. */
internal fun shownFloppyDrives(viewModel: SettingsViewModel, drives: IntRange): List<Int> =
	drives.filter { viewModel.showAdvanced || it <= 1 || viewModel.settings.driveType(it) >= 0 }

@Composable
internal fun FloppyDriveRow(
	index: Int,
	label: String,
	files: List<AmigaFile>,
	selectedPath: String,
	driveType: Int,
	onSelect: (String) -> Unit,
	onClear: () -> Unit,
	onTypeChange: (Int) -> Unit,
	/** The drive's type row; an absent drive with it hidden shows nothing. */
	showType: Boolean = true
) {
	if (!showType && driveType < 0) return
	Column(modifier = Modifier.fillMaxWidth()) {
		Text(label, style = MaterialTheme.typography.labelMedium)
		Spacer(modifier = Modifier.height(4.dp))

		if (showType) {
			SchemaChoiceRow(
				id = "floppy${index}type",
				value = driveType.toString(),
				onSelect = { value -> value.toIntOrNull()?.let(onTypeChange) }
			)
		}

		if (driveType >= 0) {
			Spacer(modifier = Modifier.height(8.dp))
			MediaSlot(
				label = stringResource(R.string.settings_storage_disk_label),
				kind = StorageMediaKind.Floppy,
				files = files,
				path = selectedPath,
				onSelect = { onSelect(it.path) },
				onEject = onClear
			)
		}
	}
}

@Composable
internal fun CdImageSlot(viewModel: SettingsViewModel, label: String = stringResource(R.string.storage_editor_cd_disc)) {
	val cds by viewModel.availableCds.collectAsState()
	MediaSlot(
		label = label,
		kind = StorageMediaKind.Cd,
		files = cds,
		path = cdImageFilePath(viewModel.settings.cdImage),
		onSelect = { selection -> viewModel.updateSettings { it.copy(cdImage = selection.path) } },
		onEject = { viewModel.updateSettings { it.copy(cdImage = EMPTY_CD_DRIVE) } }
	)
}

private enum class MountSource(val kind: MountKind, val mediaKind: StorageMediaKind) {
	Hardfile(MountKind.Hardfile, StorageMediaKind.Hardfile),
	Directory(MountKind.Directory, StorageMediaKind.Directory),
	Archive(MountKind.Directory, StorageMediaKind.Archive),
	Tape(MountKind.Tape, StorageMediaKind.Tape)
}

private fun List<MountEntry>.updatedAt(index: Int, transform: (MountEntry) -> MountEntry): List<MountEntry> =
	mapIndexed { i, mount -> if (i == index) transform(mount) else mount }

private fun List<MountEntry>.removedAt(index: Int): List<MountEntry> =
	filterIndexed { i, _ -> i != index }

internal fun MountEntry.withMedia(selection: MediaSelection): MountEntry {
	val changed = MountDefaults.withPath(this, selection.path, selection.hardfileGeometry)
	return if (selection.readOnly && !changed.readOnly) changed.copy(readOnly = true) else changed
}

@Composable
private fun MountRow(
	settings: EmulatorSettings,
	schema: SettingsSchema?,
	index: Int,
	drive: MountEntry,
	files: List<AmigaFile>,
	expanded: Boolean,
	onToggle: () -> Unit,
	onEdit: ((MountEntry) -> MountEntry) -> Unit,
	onRemove: () -> Unit,
	modifier: Modifier = Modifier
) {
	val mediaKind = when (drive.kind) {
		MountKind.Hardfile -> StorageMediaKind.Hardfile
		MountKind.Directory -> StorageMediaKind.DirectoryOrArchive
		MountKind.Tape -> StorageMediaKind.Tape
		MountKind.Cd -> null
	}
	val expandedState = stringResource(if (expanded) R.string.storage_editor_expanded else R.string.storage_editor_collapsed)
	Column(modifier = Modifier.fillMaxWidth()) {
		Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
			TextButton(
				onClick = onToggle,
				modifier = modifier.weight(1f).semantics { stateDescription = expandedState }.dpadFocusIndicator()
			) {
				Text(
					"${stringResource(R.string.settings_storage_hard_drive_label, index)} — ${mountKindLabel(drive.kind)}",
					modifier = Modifier.weight(1f)
				)
				Icon(if (expanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore, contentDescription = null)
			}
			IconButton(onClick = onRemove, modifier = Modifier.dpadFocusIndicator()) {
				Icon(Icons.Default.Delete, contentDescription = stringResource(R.string.settings_storage_remove_hard_drive))
			}
		}

		if (mediaKind != null) {
			MediaSlot(
				label = stringResource(
					if (drive.kind == MountKind.Hardfile) R.string.settings_storage_hardfile_label else R.string.settings_storage_path
				),
				kind = mediaKind,
				files = files,
				path = drive.path,
				onSelect = { selection -> onEdit { it.withMedia(selection) } },
				onEject = { onEdit { it.copy(path = "") } }
			)
		}

		if (expanded) {
			Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
				MountSettings(settings, schema, index, drive, onEdit)
			}
		}
	}
}

@Composable
private fun MountSettings(
	settings: EmulatorSettings,
	schema: SettingsSchema?,
	index: Int,
	drive: MountEntry,
	onEdit: ((MountEntry) -> MountEntry) -> Unit
) {
	if (drive.kind == MountKind.Directory || drive.kind == MountKind.Hardfile) {
		// The core refuses a device name in use (add_filesys_config).
		val inUse = stringResource(R.string.settings_storage_device_in_use)
		MountTextField(
			label = stringResource(R.string.settings_storage_device_name),
			value = drive.device,
			allowed = { MountNames.allowed(it, device = true) },
			refusal = { name ->
				inUse.takeIf {
					name.isNotEmpty() && settings.hardDrives.withIndex().any { (i, other) ->
						i != index && (other.kind == MountKind.Directory || other.kind == MountKind.Hardfile) &&
							name.equals(other.device, ignoreCase = true)
					}
				}
			}
		) { device -> onEdit { it.copy(device = device) } }
	}
	if (drive.kind == MountKind.Directory) {
		MountTextField(
			label = stringResource(R.string.settings_storage_volume_label),
			value = drive.volume,
			allowed = { MountNames.allowed(it, device = false) }
		) { volume -> onEdit { it.copy(volume = volume) } }
	}
	if (drive.kind != MountKind.Directory) {
		MountControllerControls(
			schema = schema,
			settings = settings,
			kind = drive.kind,
			controller = drive.controller,
			onControllerChange = { controller -> onEdit { it.copy(controller = controller) } }
		)
	}
	if (drive.kind == MountKind.Hardfile) {
		Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
			MountTextField(stringResource(R.string.settings_storage_sectors), drive.sectors.toString(), KeyboardType.Number, Modifier.weight(1f), allowed = Char::isDigit) {
				it.toIntOrNull()?.let { value -> onEdit { it.copy(sectors = value) } }
			}
			MountTextField(stringResource(R.string.settings_storage_surfaces), drive.surfaces.toString(), KeyboardType.Number, Modifier.weight(1f), allowed = Char::isDigit) {
				it.toIntOrNull()?.let { value -> onEdit { it.copy(surfaces = value) } }
			}
		}
		Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
			MountTextField(stringResource(R.string.settings_storage_reserved), drive.reserved.toString(), KeyboardType.Number, Modifier.weight(1f), allowed = Char::isDigit) {
				it.toIntOrNull()?.let { value -> onEdit { it.copy(reserved = value) } }
			}
			MountTextField(stringResource(R.string.settings_storage_block_size), drive.blockSize.toString(), KeyboardType.Number, Modifier.weight(1f), allowed = Char::isDigit) {
				it.toIntOrNull()?.let { value -> onEdit { it.copy(blockSize = value) } }
			}
		}
		Text(stringResource(R.string.settings_storage_rdb_geometry), style = MaterialTheme.typography.bodySmall)
	}

	if (drive.kind == MountKind.Directory || drive.kind == MountKind.Hardfile) {
		val context = LocalContext.current
		val writable by key(drive.path, drive.kind) {
			produceState<Boolean?>(null, context) {
				value = withContext(Dispatchers.IO) {
					drive.path.isNotEmpty() &&
						(drive.kind != MountKind.Directory || File(drive.path).isDirectory) &&
						SharedMedia.canWrite(context, drive.path)
				}
			}
		}
		val sourceReadOnly = writable == false && drive.path.isNotEmpty()
		SettingSwitchRow(
			label = stringResource(R.string.settings_storage_hard_drive_read_only),
			checked = drive.readOnly || sourceReadOnly,
			enabled = writable == true,
			reason = if (sourceReadOnly) stringResource(R.string.storage_editor_source_read_only) else null,
			onCheckedChange = { readOnly -> onEdit { it.copy(readOnly = readOnly) } }
		)
		val bootable = drive.bootPriority > MountEntry.BOOTPRI_NOAUTOBOOT
		SettingSwitchRow(
			label = stringResource(R.string.settings_storage_bootable),
			checked = bootable,
			onCheckedChange = { enabled ->
				onEdit { it.copy(bootPriority = if (enabled) 0 else MountEntry.BOOTPRI_NOAUTOBOOT) }
			}
		)
		MountTextField(
			label = stringResource(R.string.settings_storage_boot_priority),
			value = drive.bootPriority.toString(),
			keyboardType = KeyboardType.Number,
			enabled = bootable,
			onValueChange = { input ->
				input.toIntOrNull()?.takeIf { it in MountEntry.BOOTPRI_NOAUTOMOUNT..127 }?.let { priority ->
					onEdit { it.copy(bootPriority = priority) }
				}
			}
		)
	}
}

@Composable
private fun mountKindLabel(kind: MountKind): String = stringResource(when (kind) {
	MountKind.Directory -> R.string.settings_storage_mount_directory
	MountKind.Hardfile -> R.string.settings_storage_mount_hardfile
	MountKind.Cd -> R.string.settings_storage_mount_cd
	MountKind.Tape -> R.string.settings_storage_mount_tape
})

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun MountControllerControls(
	schema: SettingsSchema?,
	settings: EmulatorSettings,
	kind: MountKind,
	controller: String,
	onControllerChange: (String) -> Unit
) {
	val controllers = schema?.mountControllersFor(kind, settings, controller).orEmpty()
	val selected = controllers.firstOrNull { controllerMatches(controller, it.id) }
	val controllerChoices = if (selected == null) {
		listOf(controller to controller) + controllers.map { it.id to it.label }
	} else {
		controllers.map { it.id to it.label }
	}
	MountChoiceDropdown(
		label = stringResource(R.string.settings_storage_controller),
		selected = selected?.label ?: controller,
		choices = controllerChoices,
		onSelect = { id ->
			val choice = controllers.firstOrNull { it.id == id } ?: return@MountChoiceDropdown
			val units = choice.units.filter { it.supports(kind) }
			val currentUnit = controllerUnit(controller)
			val unit = units.firstOrNull { it.value == currentUnit } ?: units.firstOrNull() ?: return@MountChoiceDropdown
			onControllerChange(controllerValue(choice.id, unit.value))
		}
	)
	selected?.let { choice ->
		val units = choice.units.filter { it.supports(kind) }
		if (units.isNotEmpty()) {
			val currentUnit = controllerUnit(controller)
			MountChoiceDropdown(
				label = stringResource(R.string.settings_storage_unit),
				selected = units.firstOrNull { it.value == currentUnit }?.label ?: currentUnit.toString(),
				choices = units.map { it.value.toString() to it.label },
				onSelect = { value -> value.toIntOrNull()?.let { onControllerChange(controllerValue(choice.id, it)) } }
			)
		}
	}
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun MountChoiceDropdown(
	label: String,
	selected: String,
	choices: List<Pair<String, String>>,
	onSelect: (String) -> Unit
) {
	var expanded by remember { mutableStateOf(false) }
	ExposedDropdownMenuBox(expanded = expanded, onExpandedChange = { expanded = it }) {
		OutlinedTextField(
			value = selected,
			onValueChange = {},
			readOnly = true,
			label = { Text(label) },
			trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded) },
			modifier = Modifier
				.dpadFieldFocusIndicator()
				.dpadArrowsMoveFocus()
				.menuAnchor(ExposedDropdownMenuAnchorType.PrimaryNotEditable)
				.fillMaxWidth()
		)
		ExposedDropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
			choices.forEach { (value, text) ->
				DropdownMenuItem(
					text = { Text(text) },
					modifier = Modifier.dpadMenuItemInitialFocus(text == selected),
					onClick = {
						onSelect(value)
						expanded = false
					}
				)
			}
		}
	}
}

private fun controllerMatches(value: String, template: String): Boolean =
	Regex("^" + template.split("%d").joinToString("\\d+") { Regex.escape(it) } + "$").matches(value)

private fun controllerUnit(value: String): Int =
	Regex("""^(?:uae|ide|scsi|custom)(\d+)""").find(value)?.groupValues?.get(1)?.toIntOrNull() ?: 0

private fun controllerValue(template: String, unit: Int): String = template.replace("%d", unit.toString())

@Composable
private fun HardfileCreateDialog(
	error: Int?,
	busy: Boolean,
	onDismiss: () -> Unit,
	onCreate: (String, Int, Boolean) -> Unit
) {
	var name by remember { mutableStateOf("hardfile.hdf") }
	var sizeText by remember { mutableStateOf("100") }
	var dynamic by remember { mutableStateOf(false) }
	val size = sizeText.toIntOrNull()?.takeIf { it >= 1 }
	AlertDialog(
		onDismissRequest = { if (!busy) onDismiss() },
		title = { Text(stringResource(R.string.settings_storage_create_hardfile)) },
		text = {
			Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
				MountTextField(
					label = stringResource(R.string.storage_editor_hardfile_name),
					value = name,
					enabled = !busy,
					allowed = { it !in "/\\:,\";\r\n" },
					onValueChange = { name = it }
				)
				MountTextField(
					label = stringResource(R.string.settings_storage_hardfile_size_mb),
					value = sizeText,
					keyboardType = KeyboardType.Number,
					enabled = !busy,
					allowed = Char::isDigit,
					onValueChange = { sizeText = it }
				)
				if (sizeText.isNotBlank() && size == null) {
					Text(stringResource(R.string.settings_storage_size_minimum), color = MaterialTheme.colorScheme.error)
				}
				error?.let { Text(stringResource(it), color = MaterialTheme.colorScheme.error) }
				SettingSwitchRow(
					label = stringResource(R.string.settings_storage_dynamic_vhd),
					checked = dynamic,
					enabled = !busy,
					onCheckedChange = { dynamic = it }
				)
			}
		},
		confirmButton = {
			TextButton(
				onClick = { if (size != null) onCreate(name.trim(), size, dynamic) },
				enabled = !busy && name.isNotBlank() && size != null,
				modifier = Modifier.dpadFocusIndicator()
			) {
				Text(stringResource(if (busy) R.string.storage_editor_creating_hardfile else R.string.action_create))
			}
		},
		dismissButton = {
			TextButton(onClick = onDismiss, enabled = !busy, modifier = Modifier.dpadFocusIndicator()) {
				Text(stringResource(R.string.action_cancel))
			}
		}
	)
}

@Composable
private fun MountTextField(
	label: String,
	value: String,
	keyboardType: KeyboardType = KeyboardType.Text,
	modifier: Modifier = Modifier,
	enabled: Boolean = true,
	/** Characters the field takes; others are dropped as they are typed. */
	allowed: (Char) -> Boolean = { true },
	/** Why a value cannot be kept (shown under the field, which then keeps the last good value), or null. */
	refusal: (String) -> String? = { null },
	onValueChange: (String) -> Unit
) {
	var text by remember(value) { mutableStateOf(value) }
	val problem = refusal(text)
	val typing = rememberDpadTypingGate()
	OutlinedTextField(
		value = text,
		onValueChange = { typed ->
			val kept = typed.filter(allowed)
			text = kept
			if (refusal(kept) == null) onValueChange(kept)
		},
		label = { Text(label) },
		singleLine = true,
		readOnly = typing.readOnly,
		enabled = enabled,
		isError = problem != null,
		supportingText = problem?.let { { Text(it) } },
		keyboardOptions = KeyboardOptions(keyboardType = keyboardType, imeAction = ImeAction.Done),
		keyboardActions = KeyboardActions(onDone = { typing.stopTyping() }),
		modifier = modifier.fillMaxWidth().dpadVerticalMovesFocus().then(typing.modifier)
	)
}
