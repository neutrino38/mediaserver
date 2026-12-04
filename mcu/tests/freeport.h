/**
 * freeport.h — a free TCP port for a test server. Fixed port ranges collide
 * as soon as two test processes run at the same time.
 */
#ifndef TESTS_FREEPORT_H
#define TESTS_FREEPORT_H

#include <sys/socket.h>
#include <unistd.h>
#include <mutex>
#include <random>
#include <set>
#include "ipaddress.h"

namespace testnet
{

// A port below the kernel's ephemeral range (32768 and up), so that no
// connect() can take it between this check and the server's bind. Drawn at
// random so that two test processes rarely try the same one, and never
// returned twice in a process.
inline int FreePort(int family = AF_INET)
{
	static std::mutex mutex;
	static std::set<int> given;
	static std::mt19937 draw(std::random_device{}());
	std::lock_guard<std::mutex> lock(mutex);
	for (int attempt = 0; attempt < 1000; ++attempt)
	{
		const int port = std::uniform_int_distribution<int>(20000, 32767)(draw);
		if (given.count(port))
			continue;
		int fd = socket(family, SOCK_STREAM, 0);
		if (fd < 0)
			return 0;
		const IPEndpoint any = IPAddress::Any(family).To(port);
		const bool free = bind(fd, any, any.Len()) == 0;
		close(fd);
		if (free)
		{
			given.insert(port);
			return port;
		}
	}
	return 0;
}

} // namespace testnet

#endif
