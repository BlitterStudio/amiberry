#pragma once

#include <cstring>

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
#include <cstdint>

extern "C" {
void* amiberry_ios_hdf_open(const char* path, int writable, int64_t* size);
int amiberry_ios_hdf_read(void* handle, void* buffer, int64_t offset, int len);
int amiberry_ios_hdf_write(void* handle, const void* buffer, int64_t offset, int len);
void amiberry_ios_hdf_close(void* handle);
void amiberry_ios_pump_external_hdf_wait(void);
int amiberry_ios_external_hdf_wait_active(void);
}
#endif

namespace ios_external_hdf {

#ifdef AMIBERRY_IOS_EXTERNAL_HDF_TRIAL
bool has_open_handles();
#else
inline bool has_open_handles() { return false; }
#endif

inline bool is_path(const char* path)
{
	constexpr char prefix[] = "/amiberry-ios-hdf/";
	return path && std::strncmp(path, prefix, sizeof(prefix) - 1) == 0;
}

} // namespace ios_external_hdf
