package com.blitterstudio.amiberry.ui.screens.settings

import com.blitterstudio.amiberry.data.MediaSelection
import com.blitterstudio.amiberry.data.model.AmigaFile
import com.blitterstudio.amiberry.data.model.EmulatorSettings
import com.blitterstudio.amiberry.data.model.FileCategory
import com.blitterstudio.amiberry.data.model.ModelRomAvailability
import com.blitterstudio.amiberry.data.model.MountDefaults
import com.blitterstudio.amiberry.data.model.MountEntry
import com.blitterstudio.amiberry.data.model.MountKind
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class StoragePageOptionsTest {

	private val rom = AmigaFile(
		path = "/roms/kick31.rom",
		name = "kick31.rom",
		extension = "rom",
		size = 1,
		lastModified = 1,
		category = FileCategory.ROMS
	)

	private fun romFile(name: String) = rom.copy(path = "/roms/$name", name = name)

	@Test
	fun `the Kickstart list offers unknown images but not the AROS files or ROM key`() {
		val roms = listOf(rom, romFile("aros-rom.bin"), romFile("AROS-EXT.BIN"), romFile("ROM.KEY"))

		assertEquals(listOf(rom), kickstartRomFiles(roms))
	}

	@Test
	fun `picking AROS stores the built-in AROS value and drops the extended ROM`() {
		val settings = EmulatorSettings(romFile = "/roms/kick31.rom", romExtFile = "/roms/ext.rom")

		val aros = settings.withKickstartRom(ModelRomAvailability.arosRomFile)
		assertEquals(ModelRomAvailability.arosRomFile, aros.romFile)
		assertEquals("", aros.romExtFile)

		val kick = settings.withKickstartRom("/roms/kick13.rom")
		assertEquals("/roms/kick13.rom", kick.romFile)
		assertEquals("/roms/ext.rom", kick.romExtFile)
	}

	@Test
	fun `file dropdown is hidden only when no files and no selected path exist`() {
		assertFalse(shouldShowStorageFileDropdown(emptyList(), ""))
		assertTrue(shouldShowStorageFileDropdown(emptyList(), "/external/kick13.rom"))
		assertTrue(shouldShowStorageFileDropdown(listOf(rom), ""))
	}

	@Test
	fun `the storage page reads and writes each of the four drives by number`() {
		val settings = EmulatorSettings(
			floppy0 = "df0.adf", floppy1 = "df1.adf", floppy2 = "df2.adf", floppy3 = "df3.adf",
			floppy0Type = 0, floppy1Type = 1, floppy2Type = -1, floppy3Type = 0
		)

		(0..3).forEach { index ->
			assertEquals("df$index.adf", settings.drivePath(index))
			assertEquals("other.adf", settings.withDrivePath(index, "other.adf").drivePath(index))
			assertEquals("", settings.withDrivePath(index, "").drivePath(index))
		}
		assertEquals(1, settings.driveType(1))
		assertEquals(-1, settings.driveType(2))
		assertEquals(0, settings.withDriveType(2, 0).driveType(2))

		// Writing one drive leaves the others alone.
		assertEquals("df0.adf", settings.withDrivePath(3, "x.adf").drivePath(0))
	}

	@Test
	fun `the CD editor shows a disc only when the drive value names an image`() {
		for (empty in listOf("", "empty", "empty,delay", ".", "autodetect", ",image")) {
			assertEquals("", cdImageFilePath(empty))
		}
		assertEquals("/library/My, disc.iso", cdImageFilePath("/library/My, disc.iso"))
		assertEquals("/library/My, disc.iso", cdImageFilePath("\"/library/My, disc.iso\",delay:image"))
		assertEquals("/library/Boot.cue", cdImageFilePath("/library/Boot.cue,image"))
	}

	@Test
	fun `changing to a read only RDB updates geometry without replacing the mount`() {
		val mount = MountEntry(
			kind = MountKind.Hardfile, path = "/library/disk.hdf", device = "DH2",
			controller = "ide1", bootPriority = 4, filesystem = "FastFileSystem", sectors = 63
		)
		val selection = MediaSelection(
			path = "/amiberry-document/uri/replacement.hdf",
			readOnly = true,
			category = FileCategory.HARD_DRIVES,
			hardfileGeometry = MountDefaults.Geometry(0, 0, 0, 4096)
		)

		assertEquals(
			mount.copy(path = selection.path, readOnly = true, sectors = 0, surfaces = 0, reserved = 0, blockSize = 4096),
			mount.withMedia(selection)
		)
	}

	@Test
	fun `changing to a non RDB hardfile keeps custom geometry and read only settings`() {
		val mount = MountEntry(
			kind = MountKind.Hardfile, path = "/library/disk.hdf", readOnly = true,
			sectors = 63, surfaces = 4, reserved = 4, blockSize = 1024
		)
		val selection = MediaSelection(
			path = "/amiberry-document/uri/plain.hdf",
			readOnly = false,
			category = FileCategory.HARD_DRIVES,
			hardfileGeometry = MountDefaults.Geometry(32, 1, 2, 512)
		)

		assertEquals(mount.copy(path = selection.path), mount.withMedia(selection))
	}
}
