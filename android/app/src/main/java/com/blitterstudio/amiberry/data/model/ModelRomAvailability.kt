package com.blitterstudio.amiberry.data.model

/** What an installed ROM file is. */
sealed interface RomIdentity {
	/** A ROM the emulator's ROM table knows, by its name there ("KS ROM v1.3 (A500,A1000,A2000)"). */
	data class Kickstart(val name: String) : RomIdentity {
		/** The name people know it by: "Kickstart 1.3 (A500,A1000,A2000)". */
		val displayName: String get() = name.replaceFirst("KS ROM v", "Kickstart ")
	}

	/** One of the free AROS ROM files the emulator boots when a Kickstart is missing. */
	data object BuiltInAros : RomIdentity

	data object Unknown : RomIdentity
}

object ModelRomAvailability {

	/** The built-in AROS replacement as the emulator knows it (the schema's); null without a schema. */
	private val aros: SettingsSchema.Aros?
		get() = SettingsSchema.current?.aros

	/**
	 * The kickstart_rom_file value that boots the built-in AROS ROM (empty
	 * without a schema). No file at all would first look for a kick.rom, so
	 * the launcher names AROS explicitly.
	 */
	val arosRomFile: String
		get() = aros?.romFile.orEmpty()

	/**
	 * The ROM files for a model, and the preset configuration they belong to.
	 * [aros] is set when no Kickstart for the model is installed and it boots
	 * the built-in AROS ROM instead.
	 */
	data class SelectedRoms(
		val kick: AmigaFile?,
		val ext: AmigaFile?,
		val config: Int = 0,
		val aros: Boolean = false
	) {
		/** The model can start: with its Kickstart, or on AROS. */
		val isBootable: Boolean
			get() = kick != null || aros

		/** The kickstart_rom_file to write; empty when the model cannot start. */
		val romFile: String
			get() = kick?.path ?: if (aros) arosRomFile else ""

		val romExtFile: String
			get() = ext?.path.orEmpty()
	}

	fun availableModels(roms: List<AmigaFile>): List<AmigaModel> {
		return AmigaModel.entries.filter { model -> isModelAvailable(model, roms) }
	}

	/** The model can start, with its Kickstart or on AROS. */
	fun isModelAvailable(model: AmigaModel, roms: List<AmigaFile>): Boolean {
		return selectRomsForModel(model, roms).isBootable
	}

	/** One of the model's Kickstart ROM sets is installed. */
	fun hasKickstart(model: AmigaModel, roms: List<AmigaFile>): Boolean =
		selectRomsForModel(model, roms).kick != null

	/**
	 * After a ROM import: settings that boot AROS (or name no ROM) move to the model's
	 * Kickstart once one is installed, as the emulator would otherwise keep booting
	 * AROS. Null when nothing changes.
	 */
	fun withInstalledKickstart(settings: EmulatorSettings, roms: List<AmigaFile>): EmulatorSettings? {
		if (settings.romFile.isNotBlank() && !isBuiltInArosRom(settings.romFile)) return null
		val selected = selectRomsForModel(settings.baseModel, roms)
		val kick = selected.kick ?: return null
		return settings.copy(
			baseConfig = selected.config,
			romFile = kick.path,
			romExtFile = selected.ext?.path.orEmpty()
		)
	}

	/**
	 * The machines whose Kickstarts work in each preset's, as the ROM table names them.
	 * The 68000 machines take each other's ROM chips; from the A1200 on, a Kickstart
	 * drives its own machine's hardware.
	 */
	private val KICKSTART_MODELS: Map<String, Set<String>> = run {
		val socket68000 = setOf("A500", "A500+", "A600", "A600HD", "A2000")
		mapOf(
			"a500" to socket68000,
			"a500plus" to socket68000,
			"a600" to socket68000,
			"cdtv" to socket68000,
			"a1000" to setOf("A1000", "A500", "A2000"),
			"a1200" to setOf("A1200"),
			"a3000" to setOf("A3000"),
			"a4000" to setOf("A4000"),
			"a4000t" to setOf("A4000T"),
			"cd32" to setOf("CD32")
		)
	}

	/** The ROM IDs any of [model]'s configurations asks for in [role]. */
	private fun requestedIds(model: AmigaModel, role: String): Set<Int> =
		model.configs.asSequence()
			.flatMap { it.romSets.asSequence().flatten() }
			.filter { it.role == role }
			.flatMapTo(mutableSetOf()) { it.ids }

	/** The installed Kickstarts that work in [model]: those its presets ask for, and those made for it. */
	fun kickstartsFor(model: AmigaModel, roms: List<AmigaFile>): List<AmigaFile> {
		val requested = requestedIds(model, "kick")
		val models = KICKSTART_MODELS[model.cmdArg].orEmpty()
		return roms.mapNotNull { rom -> knownRom(rom)?.let { rom to it } }
			.filter { (_, known) -> known.role == "kick" && (known.id in requested || known.models.any(models::contains)) }
			.sortedBy { (_, known) -> known.id }
			.map { it.first }
	}

	/** The installed extended ROMs [model] uses; none for a machine without one. */
	fun extendedRomsFor(model: AmigaModel, roms: List<AmigaFile>): List<AmigaFile> {
		val requested = requestedIds(model, "ext")
		return roms.filter { detectRomId(it) in requested }
	}

	/** [model] has an extended ROM beside its Kickstart (the CDTV and CD32). */
	fun usesExtendedRom(model: AmigaModel): Boolean = requestedIds(model, "ext").isNotEmpty()

	fun romIdentity(rom: AmigaFile): RomIdentity {
		if (isBuiltInArosFile(rom)) return RomIdentity.BuiltInAros
		return knownRom(rom)?.let { RomIdentity.Kickstart(it.name) } ?: RomIdentity.Unknown
	}

	private fun knownRom(rom: AmigaFile): SettingsSchema.Rom? =
		detectRomId(rom)?.let { SettingsSchema.current?.roms?.get(it) }

	/** Whether a kickstart_rom_file value names the built-in AROS ROM (an RP9's "<file>:AROS" too). */
	fun isBuiltInArosRom(romFile: String): Boolean {
		val token = aros?.romFile?.takeIf { it.isNotEmpty() } ?: return false
		return romFile.endsWith(token)
	}

	/** The installed file is the AROS extension ROM, the second of the two AROS files. */
	fun isBuiltInArosExtension(rom: AmigaFile): Boolean =
		aros?.let { rom.name.equals(it.extFile, ignoreCase = true) } ?: false

	/** Both AROS ROM files are installed, so a model without its Kickstart can boot AROS. */
	fun hasBuiltInAros(roms: List<AmigaFile>): Boolean {
		val aros = aros ?: return false
		return listOf(aros.mainFile, aros.extFile).all { file -> roms.any { it.name.equals(file, ignoreCase = true) } }
	}

	private fun isBuiltInArosFile(rom: AmigaFile): Boolean =
		aros?.let { rom.name.equals(it.mainFile, ignoreCase = true) || rom.name.equals(it.extFile, ignoreCase = true) } ?: false

	/**
	 * Whether AROS can stand in for the model's ROMs: only for a computer
	 * that needs nothing but a Kickstart. The CD32 and CDTV play their discs
	 * with their own (extended) ROMs and boards such as the DraCo need their
	 * own boot ROM, which AROS does not replace.
	 */
	fun canBootAros(model: AmigaModel): Boolean =
		!model.hasCd && model.configs.first().romSets.all { set -> set.all { it.role == "kick" } }

	/**
	 * The ROMs a model is built with: the first ROM set (from the emulator's
	 * preset builder, in the bundled settings schema) whose every request has
	 * an installed ROM, recognised by checksum. The first configuration's
	 * sets come first; a later configuration (an A500 with Kickstart 1.2, an
	 * A3000 with 3.1) is chosen only when none of the earlier ones can be built.
	 * With none installed, a model AROS can stand in for boots the built-in
	 * AROS ROM in its first configuration.
	 */
	fun selectRomsForModel(model: AmigaModel, roms: List<AmigaFile>): SelectedRoms {
		if (roms.isEmpty()) return SelectedRoms(null, null)
		val romsById = roms
			.mapNotNull { rom -> detectRomId(rom)?.let { id -> id to rom } }
			.groupBy({ it.first }, { it.second })

		model.configs.forEachIndexed { config, presetConfig ->
			for (set in presetConfig.romSets) {
				val picks = set.map { request ->
					val id = request.ids.firstOrNull { !romsById[it].isNullOrEmpty() } ?: return@map null
					request.role to pickDeterministic(romsById[id].orEmpty())
				}
				if (picks.any { it == null }) continue
				val kick = picks.firstOrNull { it!!.first == "kick" }?.second ?: continue
				val ext = picks.firstOrNull { it!!.first == "ext" }?.second
				return SelectedRoms(kick, ext, config)
			}
		}
		return SelectedRoms(null, null, aros = canBootAros(model) && hasBuiltInAros(roms))
	}

	internal fun detectRomId(rom: AmigaFile): Int? {
		val crc = rom.crc32 ?: return null
		val masked = crc and 0xffffffffL
		// The emulator identifies a few ROMs from several files; the schema
		// lists those with no checksum, which an empty file would match.
		if (masked == 0L) return null
		return SettingsSchema.current?.roms?.values?.firstOrNull { it.crc32 == masked }?.id
	}

	private fun pickDeterministic(candidates: List<AmigaFile>): AmigaFile? {
		return candidates.sortedBy { it.name.lowercase() }.firstOrNull()
	}
}
