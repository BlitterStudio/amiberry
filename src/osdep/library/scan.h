#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace amiberry::library {

class Store;
class WhdIndex;

enum class ScanStatus { Running, Complete, Cancelled, Superseded, Incomplete, Unavailable };

struct ScanProgress
{
	ScanStatus status = ScanStatus::Running;
	std::size_t visited = 0;
	std::size_t hashed = 0;
	std::size_t published = 0;
	std::vector<std::string> errors;
};

struct ScanOptions
{
	bool full_recheck = false;
	bool ipf_available = false;
	const std::atomic_bool* cancel = nullptr;
	std::function<void(const ScanProgress&)> progress;
};

// Run on the catalogue worker, never on a render or emulation thread. The
// index is an immutable snapshot for this pass; rebuild it after DB updates.
// Progress callbacks run between batches, outside the store transaction.
ScanProgress scan_root(Store& store, const std::filesystem::path& root, const WhdIndex& index,
	const ScanOptions& options = {});

} // namespace amiberry::library
