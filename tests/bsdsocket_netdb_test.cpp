#include <cstdio>
#include <cstdlib>

#include "bsdsocket_netdb.h"

using namespace bsdsock_netdb;

FILE *host_networks_file()
{
	return tmpfile();
}

static int failures;

static void expect(bool condition, const char *message)
{
	if (!condition) {
		fprintf(stderr, "FAIL: %s\n", message);
		failures++;
	}
}

int main()
{
	FILE *networks = tmpfile();
	if (!networks) {
		perror("tmpfile");
		return 2;
	}
	/* Malformed lines are skipped; the last line has no newline. */
	fputs("# networks\ninvalid 999\nnegative -1\ntrailing 127.\n"
		"overflow 1.2.3.4.5\nbadhex 0x100\n"
		"loopback 127 loopback-net local # comment\n"
		"private 172.16 private-net\nhex 0x0a.010 octal\n"
		"all 255.255.255.255\nlast 192.0.2 test-net", networks);
	bsdsock_netent entry;

	rewind(networks);
	expect(find_network(networks, "local", 0, &entry), "an alias finds its entry");
	expect(entry.name == "loopback" && entry.network == 127 && entry.aliases.size() == 2,
		"abbreviated numbers stay unpadded and keep every alias");
	rewind(networks);
	expect(find_network(networks, "loopback", 0, &entry) && entry.network == 127, "the canonical name matches");
	rewind(networks);
	expect(find_network(networks, NULL, 0xac10, &entry), "a network number is found in host order");
	expect(entry.name == "private" && entry.aliases[0] == "private-net", "a number lookup returns name and alias");
	rewind(networks);
	expect(find_network(networks, "octal", 0, &entry) && entry.network == 0xa08, "hex and octal parts are accepted");
	rewind(networks);
	expect(find_network(networks, NULL, 0xffffffff, &entry) && entry.name == "all", "four full parts fit in 32 bits");
	rewind(networks);
	expect(find_network(networks, "test-net", 0, &entry) && entry.network == 0xc00002,
		"the final line is read without its newline");
	for (const char *name : { "invalid", "negative", "trailing", "overflow", "badhex", "absent" }) {
		rewind(networks);
		expect(!find_network(networks, name, 0, &entry), name);
	}
	rewind(networks);
	expect(!find_network(networks, NULL, 12345, &entry), "an unknown number is not found");
	fclose(networks);

	if (!failures)
		printf("bsdsocket_netdb_test: all tests passed\n");
	return failures ? 1 : 0;
}
