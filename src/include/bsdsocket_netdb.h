#pragma once

/*
 * BSD network database (networks file) parsing for the bsdsocket emulation.
 *
 * Windows has no getnetbyname()/getnetbyaddr() and libc implementations pad
 * abbreviated network numbers differently, so every host reads its networks
 * file with this one parser. Network numbers stay in host order with no
 * padding: "127" is 127 and "172.16" is 0xac10.
 */

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

struct bsdsock_netent {
	std::string name;
	std::vector<std::string> aliases;
	uint32_t network = 0;
};

/* Opens the host's networks file for reading, or returns NULL. */
FILE *host_networks_file();

namespace bsdsock_netdb {

inline bool network_number(const std::string &text, uint32_t *network)
{
	const char *part = text.c_str();
	uint32_t value = 0;
	for (int count = 0; count < 4; count++) {
		if (*part < '0' || *part > '9')
			return false;
		char *end;
		errno = 0;
		const unsigned long byte = strtoul(part, &end, 0);
		if (errno || end == part || byte > 255)
			return false;
		value = (value << 8) | static_cast<uint32_t>(byte);
		if (!*end) {
			*network = value;
			return true;
		}
		if (*end != '.')
			return false;
		part = end + 1;
	}
	return false;
}

/*
 * Finds the first entry whose canonical name or alias equals name, or, when
 * name is NULL, whose network number equals network. The last line may lack
 * its newline.
 */
inline bool find_network(FILE *file, const char *name, uint32_t network, bsdsock_netent *result)
{
	for (;;) {
		std::string line;
		int ch;
		while ((ch = fgetc(file)) != EOF && ch != '\n')
			line += static_cast<char>(ch);
		if (line.empty() && ch == EOF)
			break;
		std::istringstream fields(line.substr(0, line.find('#')));
		bsdsock_netent entry;
		std::string number, alias;
		if (!(fields >> entry.name >> number) || !network_number(number, &entry.network))
			continue;
		while (fields >> alias)
			entry.aliases.push_back(alias);
		if (name ? entry.name == name ||
			std::find(entry.aliases.begin(), entry.aliases.end(), name) != entry.aliases.end() :
			entry.network == network) {
			*result = std::move(entry);
			return true;
		}
	}
	return false;
}

inline bool lookup(const char *name, uint32_t network, bsdsock_netent *result)
{
	FILE *file = host_networks_file();
	if (!file)
		return false;
	const bool found = find_network(file, name, network, result);
	fclose(file);
	return found;
}

} // namespace bsdsock_netdb
