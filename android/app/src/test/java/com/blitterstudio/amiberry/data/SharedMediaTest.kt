package com.blitterstudio.amiberry.data

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class SharedMediaTest {
	@get:Rule val folder = TemporaryFolder()

	@Test
	fun `a disc set is not attachable until all its tracks are accessible`() {
		val cue = folder.newFile("Game.cue").apply {
			writeText("""
				FILE "Game disc.bin" BINARY
				  TRACK 01 MODE1/2352
				  INDEX 01 00:00:00
				file "audio\Track 02.wav" WAVE
				  TRACK 02 AUDIO
				  INDEX 01 00:00:00
			""".trimIndent())
		}
		assertEquals(SharedMedia.Pick.MissingCompanion("Game disc.bin"), SharedMedia.localPick(StorageMediaKind.Cd, cue))
		folder.newFile("Game disc.bin")
		assertEquals(SharedMedia.Pick.MissingCompanion("audio\\Track 02.wav"), SharedMedia.localPick(StorageMediaKind.Cd, cue))
		folder.newFolder("audio").resolve("Track 02.wav").createNewFile()
		val selected = (SharedMedia.localPick(StorageMediaKind.Cd, cue) as SharedMedia.Pick.Original).media
		assertEquals(cue.path, selected.path)
		assertTrue(selected.readOnly)
	}

	@Test
	fun `mounting a folder keeps the original path and writable contents`() {
		val shared = folder.newFolder("Shared Amiga folder")
		val picked = SharedMedia.localPick(StorageMediaKind.Directory, shared) as SharedMedia.Pick.Original
		assertEquals(shared.path, picked.media.path)
		assertEquals(!shared.canWrite(), picked.media.readOnly)
		assertNull(picked.uri)
	}

	@Test
	fun `adding a directory refuses archive files but archive and volume pickers accept them`() {
		val archive = folder.newFile("Work.zip")
		assertEquals(SharedMedia.Pick.Unsupported, SharedMedia.localPick(StorageMediaKind.Directory, archive))
		for (kind in listOf(StorageMediaKind.Archive, StorageMediaKind.DirectoryOrArchive)) {
			val picked = SharedMedia.localPick(kind, archive) as SharedMedia.Pick.Original
			assertEquals(archive.path, picked.media.path)
		}
	}
}
