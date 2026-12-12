#ifndef _INTERFACEADDRESSES_H_
#define _INTERFACEADDRESSES_H_

#include <string>
#include <vector>

#include "ipaddress.h"

/**
 * Addresses of the server read from its interfaces, for `network.public_if`
 * and `network.internal_if` (docs/conception/NET-AUTODETECT/SPEC.md).
 */
namespace InterfaceAddresses
{
	struct Address
	{
		IPAddress address;
		// IPv6 only: getifaddrs does not report them, netlink does.
		bool temporary  = false;
		bool deprecated = false;
		bool tentative  = false;
	};

	struct Interface
	{
		std::string name;
		bool up = false;	// IFF_UP and IFF_RUNNING
		std::vector<Address> addresses;
	};

	// Every interface of the host, through netlink (RTM_GETLINK, RTM_GETADDR).
	bool ReadAll(std::vector<Interface>& out, std::string& error);

	// The single usable address of `family` on interface `name`.
	// The public side (`internal` false) also drops IPv6 ULAs.
	// False with an operator-facing `error` when the interface is missing or
	// down, or carries no usable address, or several of that family.
	bool Select(const std::vector<Interface>& interfaces, const std::string& name,
	            int family, bool internal, IPAddress& out, std::string& error);
}

#endif // _INTERFACEADDRESSES_H_
