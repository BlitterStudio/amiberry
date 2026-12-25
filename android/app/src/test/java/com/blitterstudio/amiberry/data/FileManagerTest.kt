package com.blitterstudio.amiberry.data

import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.data.model.AmigaFile
import com.blitterstudio.amiberry.data.model.StoragePaths
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class FileManagerTest {

	@get:Rule
	val tempDir = TemporaryFolder()

	// --- FileCategory.fromExtension ---

	@Test
	fun `fromExtension returns FLOPPIES for floppy extensions`() {
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("adf"))
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("adz"))
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("dms"))
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("ipf"))
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("7z"))
	}

	@Test
	fun `fromExtension returns HARD_DRIVES for hd extensions`() {
		assertEquals(FileCategory.HARD_DRIVES, FileCategory.fromExtension("hdf"))
		assertEquals(FileCategory.HARD_DRIVES, FileCategory.fromExtension("hdi"))
		assertEquals(FileCategory.HARD_DRIVES, FileCategory.fromExtension("vhd"))
	}

	@Test
	fun `fromExtension returns CD_IMAGES for cd extensions`() {
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("iso"))
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("cue"))
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("chd"))
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("nrg"))
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("mds"))
	}

	@Test
	fun `fromExtension returns WHDLOAD_GAMES for archive extensions`() {
		assertEquals(FileCategory.WHDLOAD_GAMES, FileCategory.fromExtension("lha"))
		assertEquals(FileCategory.WHDLOAD_GAMES, FileCategory.fromExtension("lzx"))
		assertEquals(FileCategory.WHDLOAD_GAMES, FileCategory.fromExtension("lzh"))
	}

	@Test
	fun `fromExtension is case insensitive`() {
		assertEquals(FileCategory.ROMS, FileCategory.fromExtension("ROM"))
		assertEquals(FileCategory.ROMS, FileCategory.fromExtension("A500"))
		assertEquals(FileCategory.ROMS, FileCategory.fromExtension("CdTv"))
		assertEquals(FileCategory.FLOPPIES, FileCategory.fromExtension("ADF"))
		assertEquals(FileCategory.CD_IMAGES, FileCategory.fromExtension("ISO"))
	}

	@Test
	fun `fromExtension returns null for unknown extension`() {
		assertNull(FileCategory.fromExtension("exe"))
		assertNull(FileCategory.fromExtension("txt"))
		assertNull(FileCategory.fromExtension("jpg"))
		assertEquals(FileCategory.ROMS, FileCategory.fromExtension("roz"))
		assertNull(FileCategory.fromExtension("U1"))
		assertNull(FileCategory.fromExtension(""))
	}

	// --- Import filename safety ---

	@Test
	fun `safeImportFileName strips path traversal and directory separators`() {
		assertEquals("A500.uae", FileManager.safeImportFileName("../configs/A500.uae"))
		assertEquals("A1200.uae", FileManager.safeImportFileName("..\\configs\\A1200.uae"))
		assertEquals("game.adf", FileManager.safeImportFileName("/storage/downloads/game.adf"))
	}

	@Test
	fun `safeImportFileName replaces unsafe characters and falls back for blank names`() {
		assertEquals("bad_name_.adf", FileManager.safeImportFileName("bad:name?.adf"))
		assertEquals("imported_file", FileManager.safeImportFileName(".."))
		assertEquals("imported_file", FileManager.safeImportFileName("   "))
	}

	@Test
	fun `uniqueImportTarget does not overwrite existing imported file`() {
		val dir = tempDir.newFolder("configs")
		File(dir, "Workbench.uae").writeText("first")
		File(dir, "Workbench_1.uae").writeText("second")

		val target = FileManager.uniqueImportTarget(dir, "Workbench.uae")

		assertEquals("Workbench_2.uae", target.name)
	}

	@Test
	fun `importFileNameForCategory sanitizes and accepts matching extensions case insensitively`() {
		assertEquals(
			"Game_Disk.ADF",
			FileManager.importFileNameForCategory("../downloads/Game:Disk.ADF", FileCategory.FLOPPIES)
		)
		assertEquals(
			"Kickstart.ROM",
			FileManager.importFileNameForCategory("Kickstart.ROM", FileCategory.ROMS)
		)
		assertEquals(
			"Kickstart.CdTv",
			FileManager.importFileNameForCategory("Kickstart.CdTv", FileCategory.ROMS)
		)
	}

	@Test
	fun `importFileNameForCategory accepts every supported ROM filename`() {
		val expectedExtensions = setOf("rom", "bin", "a1000", "a500", "a600", "a1200", "a3000", "a4000", "cdtv", "cd32", "roz")

		expectedExtensions.forEach { extension ->
			val name = "Kickstart.${extension.uppercase()}"
			assertEquals(name, FileManager.importFileNameForCategory(name, FileCategory.ROMS))
		}
		assertEquals("rom.key", FileManager.importFileNameForCategory("rom.key", FileCategory.ROMS))
		assertEquals("Kickstart.U1", FileManager.importFileNameForCategory("Kickstart.U1", FileCategory.ROMS))
		assertEquals("Kickstart.u123", FileManager.importFileNameForCategory("Kickstart.u123", FileCategory.ROMS))
	}

	@Test
	fun `only rom key is recognized as an Amiga Forever key`() {
		assertTrue(FileCategory.isRomKeyFileName("rom.key"))
		assertTrue(FileCategory.isRomKeyFileName("ROM.KEY"))
		assertFalse(FileCategory.isRomKeyFileName("other.key"))
	}

	@Test
	fun `a second ROM key import replaces the native scanner key target`() {
		val roms = tempDir.newFolder(StoragePaths.ROMS)
		File(roms, "rom.key").writeText("first key")

		val target = FileManager.importTarget(roms, FileCategory.ROMS, "ROM.KEY")

		assertEquals("rom.key", target.name)
		assertEquals(File(roms, "rom.key"), target)
		assertTrue(FileManager.isRomKeyImport(FileCategory.ROMS, "ROM.KEY"))
	}

	@Test
	fun `importing the canonical ROM key onto itself retains its bytes`() {
		val key = tempDir.newFile("rom.key")
		val bytes = byteArrayOf(1, 2, 3, 4)
		key.writeBytes(bytes)

		val replaced = key.inputStream().use { FileManager.replaceImportedFile(it, key, key) }

		assertTrue(replaced)
		assertArrayEquals(bytes, key.readBytes())
	}

	@Test
	fun `an import that does not fit is refused before anything is written`() {
		val dir = tempDir.newFolder("drives")
		val gb = 1024L * 1024 * 1024
		val neverRead = object : java.io.InputStream() {
			override fun read(): Int = error("the copy started")
		}

		val error = assertThrows(FileManager.NoSpaceException::class.java) {
			FileManager.replaceImportedFile(neverRead, null, File(dir, "big.hdf"), size = 17 * gb, freeBytes = { 17 * gb + 1 })
		}

		assertEquals(17 * gb, error.requiredBytes)
		assertTrue(dir.list()!!.isEmpty())
	}

	@Test
	fun `an import of unknown size stops when the room runs out and leaves nothing behind`() {
		val dir = tempDir.newFolder("drives")
		val mb = 1024L * 1024
		val source = java.io.ByteArrayInputStream(ByteArray((70 * mb).toInt()))
		var free = 40 * mb

		assertThrows(FileManager.NoSpaceException::class.java) {
			FileManager.replaceImportedFile(source, null, File(dir, "big.hdf"), size = null, freeBytes = { free.also { free -= 32 * mb } })
		}

		assertTrue(dir.list()!!.isEmpty())
	}

	@Test
	fun `only the leftovers of interrupted imports are cleaned up`() {
		val dir = tempDir.newFolder("drives")
		val abandoned = File.createTempFile(".AmigaVision.hdf.", ".import", dir)
		val kept = listOf("AmigaVision.hdf", ".hidden.hdf", "notes.import").map { File(dir, it).apply { writeText("x") } }

		FileManager.deleteAbandonedImports(dir)

		assertFalse(abandoned.exists())
		assertTrue(kept.all { it.exists() })
	}

	@Test
	fun `importFileNameForCategory rejects unsupported ROM filenames`() {
		assertNull(FileManager.importFileNameForCategory("disk", FileCategory.FLOPPIES))
		assertNull(FileManager.importFileNameForCategory("notes.txt", FileCategory.FLOPPIES))
		assertNull(FileManager.importFileNameForCategory("archive.zip", FileCategory.WHDLOAD_GAMES))
		assertNull(FileManager.importFileNameForCategory("kickstart", FileCategory.ROMS))
		assertNull(FileManager.importFileNameForCategory("other.key", FileCategory.ROMS))
		assertNull(FileManager.importFileNameForCategory("kickstart.ux", FileCategory.ROMS))
		assertNull(FileManager.importFileNameForCategory("kickstart.zip", FileCategory.ROMS))
		assertNull(FileManager.importFileNameForCategory("kickstart.lha", FileCategory.ROMS))
		assertNull(FileManager.importFileNameForCategory("kickstart.txt", FileCategory.ROMS))
	}

	@Test
	fun `sorted imports go to the category of their filename whichever tab is open`() {
		assertEquals(FileCategory.FLOPPIES, FileManager.sortedImportCategory("/downloads/Lotus.ADF"))
		assertEquals(FileCategory.WHDLOAD_GAMES, FileManager.sortedImportCategory("Turrican.lha"))
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("kick40068.A1200"))
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("rom.key"))
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("kickstart.U1"))
		assertEquals(FileCategory.CD_IMAGES, FileManager.sortedImportCategory("game.cue"))
		assertEquals(FileCategory.HARD_DRIVES, FileManager.sortedImportCategory("wb.hdf"))
		assertNull(FileManager.sortedImportCategory("notes.txt"))
		assertNull(FileManager.sortedImportCategory("noextension"))
	}

	@Test
	fun `a ROM-sized bin is a Kickstart, a CD track bin goes with its cue sheet`() {
		val kickstart = 512L * 1024
		val track = 300L * 1024 * 1024
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("kick31.bin") { kickstart })
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("kick31.bin", importIncludesCue = true) { kickstart })
		assertEquals(FileCategory.CD_IMAGES, FileManager.sortedImportCategory("Game (Track 1).bin", importIncludesCue = true) { track })
		assertNull(FileManager.sortedImportCategory("Game (Track 1).bin") { track })
		// A provider that does not give the size: taken for a ROM, as before.
		assertEquals(FileCategory.ROMS, FileManager.sortedImportCategory("kick31.bin") { null })
	}

	@Test
	fun `an import includes a cue sheet when any of its names ends in cue`() {
		assertEquals(true, FileManager.importIncludesCue(listOf("Game (Track 1).bin", "Game.CUE")))
		assertEquals(false, FileManager.importIncludesCue(listOf("kick.bin", null, "cue")))
	}

	@Test
	fun `importCandidateForCategory accepts matching names with sanitized filename`() {
		val candidate = FileManager.importCandidateForCategory("../downloads/Game:Disk.ADF", FileCategory.FLOPPIES)

		assertEquals(FileManager.ImportCandidate.Importable("Game_Disk.ADF"), candidate)
	}

	@Test
	fun `importCandidateForCategory reports unsupported names and accepts ROM filenames`() {
		assertEquals(
			FileManager.ImportCandidate.Unsupported("notes.txt", "txt"),
			FileManager.importCandidateForCategory("notes.txt", FileCategory.FLOPPIES)
		)
		assertEquals(
			FileManager.ImportCandidate.Unsupported("disk", ""),
			FileManager.importCandidateForCategory("disk", FileCategory.FLOPPIES)
		)
		assertEquals(
			FileManager.ImportCandidate.Importable("rom.key"),
			FileManager.importCandidateForCategory("rom.key", FileCategory.ROMS)
		)
		assertEquals(
			FileManager.ImportCandidate.Importable("kickstart.roz"),
			FileManager.importCandidateForCategory("kickstart.roz", FileCategory.ROMS)
		)
		assertEquals(
			FileManager.ImportCandidate.Importable("kickstart.U1"),
			FileManager.importCandidateForCategory("kickstart.U1", FileCategory.ROMS)
		)
		assertEquals(
			FileManager.ImportCandidate.Unsupported("kickstart", ""),
			FileManager.importCandidateForCategory("kickstart", FileCategory.ROMS)
		)
	}

	// --- Managed file deletion safety ---

	@Test
	fun `deleteManagedFile deletes category files under app storage`() {
		val baseDir = tempDir.newFolder("app-storage")
		val floppyDir = File(baseDir, StoragePaths.FLOPPIES).also { it.mkdirs() }
		val floppy = File(floppyDir, "game.adf").also { it.writeText("disk") }

		val deleted = FileManager.deleteManagedFile(listOf(baseDir), amigaFile(floppy, FileCategory.FLOPPIES))

		assertTrue(deleted)
		assertFalse(floppy.exists())
	}

	@Test
	fun `deleteManagedFile allows matching media in root app storage`() {
		val baseDir = tempDir.newFolder("app-storage")
		val floppy = File(baseDir, "game.adf").also { it.writeText("disk") }

		val deleted = FileManager.deleteManagedFile(listOf(baseDir), amigaFile(floppy, FileCategory.FLOPPIES))

		assertTrue(deleted)
		assertFalse(floppy.exists())
	}

	@Test
	fun `deleteManagedFile allows supported model ROM extensions`() {
		val baseDir = tempDir.newFolder("app-storage")
		val romDir = File(baseDir, StoragePaths.ROMS).also { it.mkdirs() }
		val rom = File(romDir, "Kickstart.A1200").also { it.writeText("rom") }

		val deleted = FileManager.deleteManagedFile(listOf(baseDir), amigaFile(rom, FileCategory.ROMS))

		assertTrue(deleted)
		assertFalse(rom.exists())
	}

	@Test
	fun `deleteManagedFile refuses paths outside app storage`() {
		val baseDir = tempDir.newFolder("app-storage")
		val outside = tempDir.newFile("outside.adf").also { it.writeText("disk") }

		val deleted = FileManager.deleteManagedFile(listOf(baseDir), amigaFile(outside, FileCategory.FLOPPIES))

		assertFalse(deleted)
		assertTrue(outside.exists())
	}

	@Test
	fun `deleteManagedFile refuses wrong extensions and directories`() {
		val baseDir = tempDir.newFolder("app-storage")
		val wrongExtension = File(baseDir, "notes.txt").also { it.writeText("text") }
		val directory = File(baseDir, "folder.adf").also { it.mkdirs() }

		assertFalse(FileManager.deleteManagedFile(listOf(baseDir), amigaFile(wrongExtension, FileCategory.FLOPPIES)))
		assertFalse(FileManager.deleteManagedFile(listOf(baseDir), amigaFile(directory, FileCategory.FLOPPIES)))
		assertTrue(wrongExtension.exists())
		assertTrue(directory.exists())
	}

	@Test
	fun `isManagedCategoryFile refuses traversal outside app storage`() {
		val baseDir = tempDir.newFolder("app-storage")
		val outside = tempDir.newFile("outside.adf").also { it.writeText("disk") }
		val traversalPath = File(baseDir, "../${outside.name}").path

		assertFalse(
			FileManager.isManagedCategoryFile(
				listOf(baseDir),
				amigaFile(File(traversalPath), FileCategory.FLOPPIES)
			)
		)
		assertTrue(outside.exists())
	}

	// --- scanDirectory ---

	@Test
	fun `scanDirectory returns empty for nonexistent dir`() {
		val dir = File(tempDir.root, "nonexistent")
		val result = FileManager.scanDirectory(dir, setOf("adf"))
		assertTrue(result.isEmpty())
	}

	@Test
	fun `scanDirectory returns empty for file instead of dir`() {
		val file = tempDir.newFile("notadir.txt")
		val result = FileManager.scanDirectory(file, setOf("adf"))
		assertTrue(result.isEmpty())
	}

	@Test
	fun `scanDirectory finds files matching extensions`() {
		val dir = tempDir.newFolder(StoragePaths.FLOPPIES)
		File(dir, "game1.adf").writeText("data")
		File(dir, "game2.dms").writeText("data")
		File(dir, "readme.txt").writeText("text")

		val result = FileManager.scanDirectory(dir, setOf("adf", "dms"))

		assertEquals(2, result.size)
		assertTrue(result.any { it.name == "game1.adf" })
		assertTrue(result.any { it.name == "game2.dms" })
	}

	@Test
	fun `scanDirectory ignores files with wrong extension`() {
		val dir = tempDir.newFolder("disks")
		File(dir, "game.adf").writeText("data")
		File(dir, "notes.txt").writeText("text")
		File(dir, "image.png").writeBytes(byteArrayOf(1, 2, 3))

		val result = FileManager.scanDirectory(dir, setOf("adf"))

		assertEquals(1, result.size)
		assertEquals("game.adf", result[0].name)
	}

	@Test
	fun `scanDirectory ignores subdirectories`() {
		val dir = tempDir.newFolder("files")
		File(dir, "game.adf").writeText("data")
		File(dir, "subdir").mkdir()

		val result = FileManager.scanDirectory(dir, setOf("adf"))

		assertEquals(1, result.size)
	}

	@Test
	fun `scanDirectory returns sorted by name case-insensitive`() {
		val dir = tempDir.newFolder("sorted")
		File(dir, "Zebra.adf").writeText("z")
		File(dir, "alpha.adf").writeText("a")
		File(dir, "Beta.adf").writeText("b")

		val result = FileManager.scanDirectory(dir, setOf("adf"))

		assertEquals(3, result.size)
		assertEquals("alpha.adf", result[0].name)
		assertEquals("Beta.adf", result[1].name)
		assertEquals("Zebra.adf", result[2].name)
	}

	@Test
	fun `scanDirectory sets correct AmigaFile fields`() {
		val dir = tempDir.newFolder("test")
		val file = File(dir, "game.adf")
		file.writeText("some floppy data here")

		val result = FileManager.scanDirectory(dir, setOf("adf"))

		assertEquals(1, result.size)
		val amigaFile = result[0]
		assertEquals("game.adf", amigaFile.name)
		assertEquals("adf", amigaFile.extension)
		assertEquals(file.absolutePath, amigaFile.path)
		assertEquals(file.length(), amigaFile.size)
		assertTrue(amigaFile.lastModified > 0)
	}

	@Test
	fun `scanDirectory matches extensions case-insensitively`() {
		val dir = tempDir.newFolder("mixed")
		File(dir, "game1.ADF").writeText("data")
		File(dir, "game2.Adf").writeText("data")
		File(dir, "game3.adf").writeText("data")

		val result = FileManager.scanDirectory(dir, setOf("adf"))

		assertEquals(3, result.size)
	}

	@Test
	fun `scanDirectory finds every supported Kickstart ROM filename`() {
		val dir = tempDir.newFolder(StoragePaths.ROMS)
		File(dir, "Kickstart.A500").writeText("a500")
		File(dir, "Bootstrap.A1000").writeText("a1000")
		File(dir, "CDTV.CdTv").writeText("cdtv")
		File(dir, "Encrypted.roz").writeText("roz")
		File(dir, "Cloanto.U1").writeText("u1")
		File(dir, "rom.key").writeText("key")
		File(dir, "Archive.zip").writeText("zip")

		val result = FileManager.scanDirectory(dir, FileCategory.ROMS.extensions, FileCategory.ROMS)

		assertEquals(
			listOf("Bootstrap.A1000", "CDTV.CdTv", "Cloanto.U1", "Encrypted.roz", "Kickstart.A500", "rom.key"),
			result.map { it.name }
		)
		assertTrue(result.all { it.category == FileCategory.ROMS && it.crc32 != null })
	}

	@Test
	fun `scanDirectory calculates CRC32 only for roms dir`() {
		val romsDir = tempDir.newFolder(StoragePaths.ROMS)
		File(romsDir, "kick.rom").writeText("kickstart data")

		val floppiesDir = tempDir.newFolder(StoragePaths.FLOPPIES)
		File(floppiesDir, "game.adf").writeText("floppy data")

		val romResults = FileManager.scanDirectory(romsDir, setOf("rom"))
		val floppyResults = FileManager.scanDirectory(floppiesDir, setOf("adf"))

		assertEquals(1, romResults.size)
		assertNotNull(romResults[0].crc32)

		assertEquals(1, floppyResults.size)
		assertNull(floppyResults[0].crc32)
	}

	@Test
	fun `scanDirectory calculates CRC32 when category is supplied`() {
		val whdbootDir = tempDir.newFolder(StoragePaths.WHDBOOT)
		val kickstartsDir = File(whdbootDir, "save-data/Kickstarts")
		kickstartsDir.mkdirs()
		File(kickstartsDir, "kick.rom").writeText("kickstart data")

		val result = FileManager.scanDirectory(kickstartsDir, setOf("rom"), FileCategory.ROMS)

		assertEquals(1, result.size)
		assertEquals(FileCategory.ROMS, result[0].category)
		assertNotNull(result[0].crc32)
	}

	@Test
	fun `scanDirectory CRC32 is consistent for same content`() {
		val dir = tempDir.newFolder(StoragePaths.ROMS)
		File(dir, "kick1.rom").writeText("identical content")
		File(dir, "kick2.rom").writeText("identical content")

		val result = FileManager.scanDirectory(dir, setOf("rom"))

		assertEquals(2, result.size)
		assertNotNull(result[0].crc32)
		assertNotNull(result[1].crc32)
		assertEquals(result[0].crc32, result[1].crc32)
	}

	@Test
	fun `scanDirectory CRC32 differs for different content`() {
		val dir = tempDir.newFolder(StoragePaths.ROMS)
		File(dir, "kick13.rom").writeText("kickstart 1.3")
		File(dir, "kick31.rom").writeText("kickstart 3.1")

		val result = FileManager.scanDirectory(dir, setOf("rom"))

		assertEquals(2, result.size)
		assertNotNull(result[0].crc32)
		assertNotNull(result[1].crc32)
		assertNotEquals(result[0].crc32, result[1].crc32)
	}

	// --- AmigaFile.sizeDisplay ---

	@Test
	fun `sizeDisplay formats bytes correctly`() {
		val dir = tempDir.newFolder("sizes")

		// Small file (bytes)
		File(dir, "tiny.adf").writeBytes(ByteArray(500))
		// Medium file (KB)
		File(dir, "medium.adf").writeBytes(ByteArray(50_000))

		val result = FileManager.scanDirectory(dir, setOf("adf"))
		val byName = result.associateBy { it.name }

		assertEquals("500 B", byName["tiny.adf"]!!.sizeDisplay)
		assertEquals("48 KB", byName["medium.adf"]!!.sizeDisplay)
	}

	// --- FileCategory properties ---

	@Test
	fun `FileCategory dirNames are unique`() {
		val dirNames = FileCategory.entries.map { it.dirName }
		assertEquals(dirNames.size, dirNames.toSet().size)
	}

	@Test
	fun `FileCategory extensions have no overlap between categories`() {
		val allExtensions = mutableSetOf<String>()
		for (category in FileCategory.entries) {
			for (ext in category.extensions) {
				assertTrue(
					"Extension '$ext' appears in multiple categories",
					allExtensions.add(ext)
				)
			}
		}
	}

	private fun amigaFile(file: File, category: FileCategory): AmigaFile =
		AmigaFile(
			path = file.path,
			name = file.name,
			extension = file.extension.lowercase(),
			size = if (file.isFile) file.length() else 0L,
			lastModified = file.lastModified(),
			category = category
		)

	@Test
	fun `deleteManagedFile deletes files in the category's configured folder`() {
		val baseDir = tempDir.newFolder("app-storage-configured")
		val configured = tempDir.newFolder("configured-floppies")
		val floppy = File(configured, "game.adf").also { it.writeText("disk") }

		val deleted = FileManager.deleteManagedFile(
			listOf(baseDir, configured),
			amigaFile(floppy, FileCategory.FLOPPIES)
		)

		assertTrue(deleted)
		assertFalse(floppy.exists())
	}

	@Test
	fun `deleteManagedFile refuses a folder that is neither app storage nor the configured one`() {
		val baseDir = tempDir.newFolder("app-storage-other")
		val configured = tempDir.newFolder("configured-other")
		val elsewhere = tempDir.newFolder("elsewhere")
		val floppy = File(elsewhere, "game.adf").also { it.writeText("disk") }

		assertFalse(
			FileManager.deleteManagedFile(
				listOf(baseDir, configured),
				amigaFile(floppy, FileCategory.FLOPPIES)
			)
		)
		assertTrue(floppy.exists())
	}

	@Test
	fun `a ROM listed from a moved WHDBoot folder's kickstarts can be deleted`() {
		val external = tempDir.newFolder("app-storage-whdboot")
		val whdboot = tempDir.newFolder("shared-whdboot")
		val kickstarts = File(whdboot, "save-data/Kickstarts").also { it.mkdirs() }
		val rom = File(kickstarts, "kick40068.A1200").also { it.writeText("rom") }
		val conf = tempDir.newFile("amiberry-whdboot.conf").also { it.writeText("whdboot_path=${whdboot.path}\n") }

		// The same roots the Library lists the ROMs from authorise the delete.
		val roots = ContentFolders.libraryRoots(FileCategory.ROMS, conf, external)
		assertTrue(roots.contains(kickstarts))
		assertTrue(FileManager.deleteManagedFile(roots, amigaFile(rom, FileCategory.ROMS)))
		assertFalse(rom.exists())
	}
}
