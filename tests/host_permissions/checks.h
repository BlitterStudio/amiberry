#pragma once

#include <cstdio>
#include <cstdlib>

// Release builds define NDEBUG. Fail the process even if the emulator routes
// stderr to its own log, and leave the failing check in the scratch directory.
#define CHECK(condition) do { \
	if (!(condition)) { \
		if (FILE *logfile = fopen("failed", "w")) { \
			fprintf(logfile, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
			fclose(logfile); \
		} \
		std::_Exit(1); \
	} \
} while (0)

void test_guest_config();
void test_guest_traps();
void test_floppy();
void test_filesystem();
void test_ide();
void test_cd();
uae_u8 *restore_test_disk(uae_u8 *data, size_t len);
