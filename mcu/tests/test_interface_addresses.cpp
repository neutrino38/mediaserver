/**
 * test_interface_addresses.cpp — public_if / internal_if
 * (docs/conception/NET-AUTODETECT/SPEC.md §4).
 *
 * Select is pure: the interfaces are written by hand. ReadAll is checked
 * against getifaddrs on the host itself.
 */
#include <gtest/gtest.h>

#include <ifaddrs.h>

#include <set>
#include <string>

#include "interfaceaddresses.h"

using InterfaceAddresses::Address;
using InterfaceAddresses::Interface;

namespace
{

Address A(const char* text, bool temporary = false, bool deprecated = false, bool tentative = false)
{
	Address address;
	address.address    = IPAddress::Parse(text);
	address.temporary  = temporary;
	address.deprecated = deprecated;
	address.tentative  = tentative;
	return address;
}

Interface If(const char* name, std::vector<Address> addresses, bool up = true)
{
	Interface entry;
	entry.name      = name;
	entry.up        = up;
	entry.addresses = std::move(addresses);
	return entry;
}

struct Choice
{
	bool ok;
	std::string address;
	std::string error;
};

Choice Pick(const std::vector<Interface>& interfaces, const char* name, int family, bool internal = false)
{
	IPAddress out;
	std::string error;
	const bool ok = InterfaceAddresses::Select(interfaces, name, family, internal, out, error);
	return { ok, out.ToString(), error };
}

}

TEST(InterfaceAddresses, TheSingleUsableAddressIsTaken)
{
	const std::vector<Interface> host = {
		If("lo",   { A("127.0.0.1"), A("::1") }),
		If("eth0", { A("192.0.2.5"), A("fe80::1"), A("2001:db8::5") }),
	};

	const Choice v4 = Pick(host, "eth0", AF_INET);
	ASSERT_TRUE(v4.ok) << v4.error;
	EXPECT_EQ("192.0.2.5", v4.address);

	const Choice v6 = Pick(host, "eth0", AF_INET6);
	ASSERT_TRUE(v6.ok) << v6.error;
	EXPECT_EQ("2001:db8::5", v6.address) << "the link-local does not count";
}

TEST(InterfaceAddresses, APrivateV4IsKeptOnThePublicSide)
{
	const std::vector<Interface> host = { If("eth0", { A("10.0.0.5") }) };

	const Choice choice = Pick(host, "eth0", AF_INET, false);
	ASSERT_TRUE(choice.ok) << "behind a 1:1 NAT, the public side is a RFC 1918 address: " << choice.error;
	EXPECT_EQ("10.0.0.5", choice.address);
}

TEST(InterfaceAddresses, AMissingInterfaceIsRefused)
{
	const std::vector<Interface> host = { If("eth0", { A("192.0.2.5") }) };

	const Choice choice = Pick(host, "eth1", AF_INET);
	EXPECT_FALSE(choice.ok);
	EXPECT_EQ("interface eth1 does not exist", choice.error);
}

TEST(InterfaceAddresses, AnInterfaceThatIsNotUpIsRefused)
{
	const std::vector<Interface> host = { If("eth0", { A("192.0.2.5") }, false) };

	const Choice choice = Pick(host, "eth0", AF_INET);
	EXPECT_FALSE(choice.ok);
	EXPECT_EQ("interface eth0 is not up", choice.error);
}

TEST(InterfaceAddresses, SeveralAddressesOfAFamilyAreRefusedAndListed)
{
	const std::vector<Interface> host = {
		If("eth0", { A("203.0.113.5"), A("203.0.113.6"), A("2001:db8::5") }),
		If("eth1", { A("10.0.0.5"), A("10.0.0.6") }),
	};

	const Choice v4 = Pick(host, "eth0", AF_INET);
	EXPECT_FALSE(v4.ok);
	EXPECT_EQ("interface eth0 has 2 usable IPv4 addresses (203.0.113.5, 203.0.113.6): choose one with public_ip", v4.error);

	const Choice v6 = Pick(host, "eth0", AF_INET6);
	EXPECT_TRUE(v6.ok) << "the rule applies per family: " << v6.error;

	const Choice internal = Pick(host, "eth1", AF_INET, true);
	EXPECT_FALSE(internal.ok);
	EXPECT_NE(std::string::npos, internal.error.find("choose one with internal_ip")) << internal.error;
}

TEST(InterfaceAddresses, TemporaryDeprecatedAndTentativeV6AreDropped)
{
	const std::vector<Interface> host = {
		If("eth0", {
			A("2001:db8::aaaa", true),
			A("2001:db8::bbbb", false, true),
			A("2001:db8::cccc", false, false, true),
			A("2001:db8::5"),
		}),
	};

	const Choice choice = Pick(host, "eth0", AF_INET6);
	ASSERT_TRUE(choice.ok) << choice.error;
	EXPECT_EQ("2001:db8::5", choice.address);
}

TEST(InterfaceAddresses, NoUsableAddressNamesWhatWasSeen)
{
	const std::vector<Interface> host = { If("eth0", { A("192.0.2.5"), A("fe80::1"), A("2001:db8::9", true) }) };

	const Choice choice = Pick(host, "eth0", AF_INET6);
	EXPECT_FALSE(choice.ok);
	EXPECT_EQ("interface eth0 has no usable IPv6 address (seen: fe80::1 loopback, link-local or multicast; 2001:db8::9 temporary)", choice.error);
}

TEST(InterfaceAddresses, AnUlaCountsOnTheInternalSideOnly)
{
	const std::vector<Interface> host = { If("eth1", { A("fd00::5") }) };

	EXPECT_FALSE(Pick(host, "eth1", AF_INET6, false).ok);

	const Choice internal = Pick(host, "eth1", AF_INET6, true);
	ASSERT_TRUE(internal.ok) << internal.error;
	EXPECT_EQ("fd00::5", internal.address);
}

// Netlink reads what getifaddrs reads: same interfaces, same addresses.
TEST(InterfaceAddresses, ReadAllAgreesWithGetifaddrs)
{
	std::vector<Interface> interfaces;
	std::string error;
	ASSERT_TRUE(InterfaceAddresses::ReadAll(interfaces, error)) << error;

	std::set<std::string> fromNetlink;
	for (const Interface& entry : interfaces)
		for (const Address& address : entry.addresses)
			fromNetlink.insert(entry.name + " " + address.address.ToString());

	ifaddrs* list = nullptr;
	ASSERT_EQ(0, getifaddrs(&list));
	std::set<std::string> fromGetifaddrs;
	for (ifaddrs* p = list; p; p = p->ifa_next)
		if (p->ifa_addr && (p->ifa_addr->sa_family == AF_INET || p->ifa_addr->sa_family == AF_INET6))
			fromGetifaddrs.insert(std::string(p->ifa_name) + " " + IPAddress::FromSockaddr(p->ifa_addr).ToString());
	freeifaddrs(list);

	ASSERT_FALSE(fromGetifaddrs.empty());
	EXPECT_EQ(fromGetifaddrs, fromNetlink);
}

TEST(InterfaceAddresses, TheLoopbackInterfaceHasNoUsableAddress)
{
	std::vector<Interface> interfaces;
	std::string error;
	ASSERT_TRUE(InterfaceAddresses::ReadAll(interfaces, error)) << error;

	const Choice choice = Pick(interfaces, "lo", AF_INET);
	EXPECT_FALSE(choice.ok);
	EXPECT_NE(std::string::npos, choice.error.find("127.0.0.1 loopback")) << choice.error;
}
