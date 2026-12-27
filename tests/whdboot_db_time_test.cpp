#include "whdboot_db_time.h"

#include <cstdio>
#include <string>

static int failures;

static void expect(const std::string& actual, const std::string& expected, const char* what)
{
	if (actual == expected)
		return;
	std::fprintf(stderr, "FAIL: %s\n  expected: %s\n  actual:   %s\n", what, expected.c_str(), actual.c_str());
	failures++;
}

int main()
{
	const std::string upstream = "2026-12-25 at 03:00:03";
	const auto older = whdboot_db_time("2026-12-25T08:00:11Z", upstream);
	const auto newer = whdboot_db_time("2026-12-26T23:53:05Z", upstream);

	expect(newer, "2026-12-26 23:53:05 UTC", "the database's own build time wins over the XML's");
	expect(whdboot_db_time("", upstream), upstream, "a database without a build time reports the XML's");

	const auto changed = whdboot_updated_message(older, newer);
	expect(changed, "WHDBooter files updated.\n\nGame database updated.\n"
		"Previous: 2026-12-25 08:00:11 UTC\nNew: 2026-12-26 23:53:05 UTC",
		"an update to the database is reported although the XML is the same");
	expect(whdboot_updated_message(newer, newer),
		"WHDBooter files updated.\n\nThe game database is unchanged.\nBuilt: 2026-12-26 23:53:05 UTC",
		"the same database is reported as unchanged");
	expect(whdboot_updated_message("", newer),
		"WHDBooter files updated.\n\nGame database built: 2026-12-26 23:53:05 UTC",
		"a first download has no previous time");

	return failures ? 1 : 0;
}
