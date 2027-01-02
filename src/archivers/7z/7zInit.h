#pragma once

#include "7zCrc.h"

// The SDK writes one global table and dispatch pointer. The scanner, 7z and
// XZ readers must all wait for the same initialization, even on first use.
inline void ensure_7z_crc_initialized()
{
	static const bool ready = (CrcGenerateTable(), true);
	(void)ready;
}
